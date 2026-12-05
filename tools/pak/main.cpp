#include "internal/blah_pak.h"

#include <chrono>
#include <iostream>
#include <limits>
#include <set>
#include <sstream>

namespace {
	using namespace Blah::Pak;

	struct Package {
		std::string				 name;
		std::string				 mount;
		fs::path				 output;
		std::vector<fs::path>	 directories;
		std::vector<std::string> include, exclude;
	};

	// Match UTF-8 bytes. A single star and question mark stay within a
	// component.
	bool matches(std::string_view pattern, std::string_view path) {
		std::vector<bool> matched(path.size() + 1), next(path.size() + 1);
		matched[0] = true;
		for (size_t i = 0; i < pattern.size(); ++i) {
			std::fill(next.begin(), next.end(), false);
			const char token = pattern[i];
			if (token == '*') {
				const bool recursive =
					i + 1 < pattern.size() && pattern[i + 1] == '*';
				if (recursive)
					++i;
				if (recursive && i + 1 < pattern.size() &&
					pattern[i + 1] == '/') {
					++i;
					bool started = false;
					for (size_t j = 0; j <= path.size(); ++j) {
						next[j] =
							matched[j] || (started && j && path[j - 1] == '/');
						started = started || matched[j];
					}
				} else {
					next[0] = matched[0];
					for (size_t j = 1; j <= path.size(); ++j)
						next[j] =
							matched[j] ||
							(next[j - 1] && (recursive || path[j - 1] != '/'));
				}
			} else {
				for (size_t j = 0; j < path.size(); ++j)
					next[j + 1] =
						matched[j] &&
						(token == path[j] || (token == '?' && path[j] != '/'));
			}
			matched.swap(next);
		}
		return matched.back();
	}

	bool matches_any(const std::vector<std::string> &patterns,
					 const std::string				&path) {
		return std::any_of(
			patterns.begin(), patterns.end(),
			[&](const auto &pattern) { return matches(pattern, path); });
	}

	struct Staging {
		fs::path path;
		explicit Staging(const fs::path &destination) {
			const auto stamp =
				std::chrono::steady_clock::now().time_since_epoch().count();
			for (int attempt = 0; attempt < 100; ++attempt) {
				path = destination.parent_path() /
					   (".blah-pak-" + std::to_string(stamp) + "-" +
						std::to_string(attempt));
				if (fs::create_directory(path))
					return;
			}
			throw std::runtime_error("Cannot create PAK staging directory");
		}
		~Staging() {
			std::error_code error;
			fs::remove_all(path, error);
		}
	};

	void replace(const fs::path &source, const fs::path &destination) {
#ifdef _WIN32
		if (!MoveFileExW(source.c_str(), destination.c_str(),
						 MOVEFILE_REPLACE_EXISTING))
			throw std::runtime_error("Cannot publish " +
									 destination.u8string());
#else
		fs::rename(source, destination);
#endif
	}

	bool identical(const fs::path &a, const fs::path &b) {
		if (!fs::is_regular_file(b) || fs::file_size(a) != fs::file_size(b))
			return false;
		auto					lhs = input(a);
		auto					rhs = input(b);
		std::array<char, 65536> left, right;
		do {
			lhs.read(left.data(), left.size());
			rhs.read(right.data(), right.size());
			if (lhs.gcount() != rhs.gcount() ||
				!std::equal(left.data(), left.data() + lhs.gcount(),
							right.data()))
				return false;
		} while (lhs && rhs);
		return lhs.eof() && rhs.eof() && !lhs.bad() && !rhs.bad();
	}

	void pack(const Package &package, std::set<fs::path> &dependencies) {
		mount_name(package.mount);
		if (package.output.empty() || package.directories.empty())
			throw std::runtime_error(
				"Packing requires an output and at least one source directory");
		const auto output = fs::absolute(package.output).lexically_normal();
		require_real_path(output);
		std::map<std::string, std::pair<Entry, fs::path>> entries;
		u64												  index_size = 0;
		std::set<std::string>							  paths;
		for (const auto &directory: package.directories) {
			require_real_path(directory);
			const auto root = fs::canonical(directory);
			for (auto parent						  = output.parent_path();
				 parent != parent.root_path(); parent = parent.parent_path())
				if (fs::exists(parent) && fs::equivalent(parent, root))
					throw std::runtime_error(
						"Archive output must be outside source directories");
			if (root == root.root_path())
				throw std::runtime_error(
					"A filesystem root cannot be a package source");
			dependencies.insert(root);
			scan(
				root,
				[&](const std::string &path, const fs::path &source) {
					if ((!package.include.empty() &&
						 !matches_any(package.include, path)) ||
						matches_any(package.exclude, path))
						return;
					dependencies.insert(source);
					paths.insert(path);
					if (fs::exists(output) && fs::equivalent(output, source))
						throw std::runtime_error(
							"Archive output aliases a source file");
					auto id = identifier(path);
					index_size += 40 + id.size() + path.size();
					if (entries.size() >= max_entries || index_size > max_index)
						throw std::runtime_error(
							"Package exceeds index limits");
					auto [found, inserted] = entries.emplace(
						id, std::make_pair(Entry{path}, source));
					if (!inserted)
						throw std::runtime_error(
							"Resource collision: " +
							found->second.second.u8string() + " and " +
							source.u8string());
				},
				[&](const fs::path &directory) {
					dependencies.insert(directory);
				});
		}

		validate_layout(paths);
		fs::create_directories(output.parent_path());
		Staging		  staging(output);
		const auto	  temporary = staging.path / "archive";
		std::ofstream out(temporary, std::ios::binary);
		if (!out)
			throw std::runtime_error("Cannot create " + temporary.u8string());
		out.write("BPAK", 4);
		number(out, 1, 4);
		number(out, entries.size(), 8);
		number(out, 0, 8);
		for (auto &[id, resource]: entries) {
			auto &[entry, source] = resource;
			require_real_path(source);
			auto in		   = input(source);
			entry.offset   = static_cast<u64>(out.tellp());
			entry.size	   = fs::file_size(source);
			entry.checksum = transfer(in, entry.size, &out);
			if (in.peek() != std::char_traits<char>::eof())
				throw std::runtime_error("Source changed during packing: " +
										 source.u8string());
		}
		const auto index_offset = static_cast<u64>(out.tellp());
		for (const auto &[id, resource]: entries) {
			const auto &entry = resource.first;
			string(out, id);
			string(out, entry.path);
			number(out, entry.offset, 8);
			number(out, entry.size, 8);
			number(out, entry.size, 8);
			number(out, 0, 4);
			number(out, entry.checksum, 4);
		}
		out.seekp(16);
		number(out, index_offset, 8);
		out.close();
		if (!out)
			throw std::runtime_error("Cannot finish archive: " +
									 output.u8string());

		if (!identical(temporary, output))
			replace(temporary, output);
	}

	void verify(std::istream &in, const Index &index) {
		for (const auto &[id, entry]: index) {
			in.seekg(static_cast<std::streamoff>(entry.offset));
			if (transfer(in, entry.size) != entry.checksum)
				throw std::runtime_error("Checksum mismatch: " + id);
		}
	}

	void extract(std::istream &in, const Index &index,
				 const fs::path &destination) {
		const auto output = fs::absolute(destination).lexically_normal();
		require_real_path(output);
		if (fs::exists(output))
			throw std::runtime_error(
				"Extraction destination must be a new directory");
		fs::create_directories(output.parent_path());
		Staging	   staging(output);
		const auto tree = staging.path / "files";
		fs::create_directory(tree);
		std::set<fs::path> created_directories{tree};
		for (const auto &[id, entry]: index) {
			in.seekg(static_cast<std::streamoff>(entry.offset));
			const auto			  path = tree / fs::u8path(entry.path);
			std::vector<fs::path> missing;
			for (auto parent = path.parent_path();
				 !created_directories.count(parent);
				 parent = parent.parent_path())
				missing.push_back(parent);
			for (auto dir = missing.rbegin(); dir != missing.rend(); ++dir) {
				if (!fs::create_directory(*dir))
					throw std::runtime_error(
						"Extraction directory collides on this filesystem: " +
						entry.path);
				created_directories.insert(*dir);
			}
			if (fs::exists(path))
				throw std::runtime_error(
					"Extraction path collides on this filesystem: " +
					entry.path);
			std::ofstream out(path, std::ios::binary);
			if (!out || transfer(in, entry.size, &out) != entry.checksum)
				throw std::runtime_error("Cannot extract " + id);
			out.close();
			if (!out)
				throw std::runtime_error("Cannot finish extracting " + id);
		}
		fs::rename(tree, output);
	}

	// Parser for the package schema's TOML subset: array-of-tables, strings
	// and string arrays. Reject unsupported fields and syntax.
	class Config {
	  public:
		explicit Config(std::istream &input) : in(input) {
		}
		std::vector<Package> parse(const fs::path &base) {
			std::vector<Package> packages;
			while (peek() != EOF) {
				expect('[');
				expect('[');
				if (word() != "package")
					fail();
				expect(']');
				expect(']');
				Package					 package;
				std::vector<std::string> fields;
				while (peek() != EOF && peek() != '[') {
					const auto key = word();
					if (std::find(fields.begin(), fields.end(), key) !=
						fields.end())
						fail();
					fields.push_back(key);
					expect('=');
					if (key == "name")
						package.name = quoted();
					else if (key == "mount")
						package.mount = quoted();
					else if (key == "output")
						package.output = base / fs::u8path(quoted());
					else if (key == "include")
						package.include = array();
					else if (key == "exclude")
						package.exclude = array();
					else if (key == "directories") {
						for (const auto &value: array())
							package.directories.push_back(base /
														  fs::u8path(value));
					} else if (key == "compression") {
						if (quoted() != "none")
							throw std::runtime_error(
								"PAK v1 supports only compression = \"none\"");
					} else {
						throw std::runtime_error("Unknown package field: " +
												 key);
					}
				}
				if (package.name.empty() || package.mount.empty() ||
					package.output.empty() || package.directories.empty())
					fail();
				for (const auto &previous: packages)
					if (previous.name == package.name ||
						previous.output.lexically_normal() ==
							package.output.lexically_normal())
						throw std::runtime_error(
							"Duplicate package name or output: " +
							package.name);
				packages.push_back(std::move(package));
			}
			if (packages.empty())
				fail();
			return packages;
		}

	  private:
		std::istream &in;

		[[noreturn]] void fail() const {
			throw std::runtime_error("Invalid resource package configuration");
		}

		int peek() {
			while (in) {
				const auto ch = in.peek();
				if (ch == '#')
					in.ignore(std::numeric_limits<std::streamsize>::max(),
							  '\n');
				else if (ch == ' ' || ch == '\r' || ch == '\n' || ch == '\t')
					in.get();
				else
					return ch;
			}
			return EOF;
		}

		void expect(char ch) {
			if (peek() != ch)
				fail();
			in.get();
		}

		std::string word() {
			peek();
			std::string result;
			while (in.peek() >= 'a' && in.peek() <= 'z')
				result += static_cast<char>(in.get());
			if (result.empty())
				fail();
			return result;
		}

		std::string quoted() {
			const auto quote = peek();
			if (quote != '"' && quote != '\'')
				fail();
			in.get();
			std::string result;
			for (auto ch = in.get(); ch != quote; ch = in.get()) {
				if (ch < 32)
					fail();
				if (ch == '\\' && quote == '"') {
					ch = in.get();
					if (ch != '\\' && ch != '"')
						fail();
				}
				result += static_cast<char>(ch);
			}
			return result;
		}

		std::vector<std::string> array() {
			expect('[');
			std::vector<std::string> result;
			while (peek() != ']') {
				result.push_back(quoted());
				if (peek() != ',')
					break;
				in.get();
			}
			expect(']');
			return result;
		}
	};

	std::string dep_escape(const fs::path &path) {
		std::string result;
		for (char ch: path.generic_u8string()) {
			if (ch == '$')
				result += '$';
			if (ch == ' ' || ch == '#' || ch == '\\')
				result += '\\';
			result += ch;
		}
		return result;
	}

	void write_depfile(const fs::path &depfile, const fs::path &target,
					   const std::set<fs::path> &dependencies) {
		std::ofstream out(depfile, std::ios::binary);
		out << dep_escape(target) << ':';
		for (const auto &dependency: dependencies)
			out << ' ' << dep_escape(dependency);
		out << '\n';
		out.close();
		if (!out)
			throw std::runtime_error("Cannot write packaging depfile");
	}

	void usage() {
		std::cerr << "blah-pak pack DIRECTORY... -o ARCHIVE --mount NAME "
					 "[--include GLOB] [--exclude GLOB] [--compression none]\n"
					 "blah-pak pack --config resources.toml [--package NAME] "
					 "[-o ARCHIVE]\n"
					 "blah-pak list|inspect|verify ARCHIVE\n"
					 "blah-pak extract ARCHIVE -o NEW_DIRECTORY\n";
	}
} // namespace

static int run(const std::vector<std::string> &argv) {
	const auto argc = argv.size();
	if (argc < 3) {
		usage();
		return 2;
	}
	try {
		const std::string command = argv[1];
		if (command == "pack") {
			Package package;
			package.mount = "assets";
			fs::path		   config, depfile, dep_target;
			std::set<fs::path> dependencies;
			std::string		   selection;
			bool			   direct = false;
			for (size_t i = 2; i < argc; ++i) {
				const std::string option = argv[i];
				auto			  arg	 = [&]() -> std::string {
					if (++i == argc)
						throw std::runtime_error("Missing value for " + option);
					return argv[i];
				};
				if (option == "-o")
					package.output = fs::u8path(arg());
				else if (option == "--depfile")
					depfile = fs::u8path(arg());
				else if (option == "--dep-target")
					dep_target = fs::u8path(arg());
				else if (option == "--config")
					config = fs::u8path(arg());
				else if (option == "--package")
					selection = arg();
				else {
					direct = true;
					if (option == "--mount")
						package.mount = arg();
					else if (option == "--include")
						package.include.push_back(arg());
					else if (option == "--exclude")
						package.exclude.push_back(arg());
					else if (option == "--compression") {
						if (arg() != "none")
							throw std::runtime_error(
								"PAK v1 supports only uncompressed entries");
					} else if (option.empty() || option.front() == '-')
						throw std::runtime_error("Unknown option " + option);
					else
						package.directories.push_back(fs::u8path(option));
				}
			}
			if (config.empty()) {
				if (!selection.empty())
					throw std::runtime_error("--package requires --config");
				pack(package, dependencies);
			} else {
				if (direct || (!package.output.empty() && selection.empty()))
					throw std::runtime_error("Configuration requires --package "
											 "for an output override");
				auto stream = input(config);
				bool found	= false;
				for (auto &item:
					 Config(stream).parse(fs::absolute(config).parent_path())) {
					if (!selection.empty() && item.name != selection)
						continue;
					if (!package.output.empty())
						item.output = package.output;
					pack(item, dependencies);
					found = true;
				}
				if (!found)
					throw std::runtime_error("Unknown package: " + selection);
			}
			if (!depfile.empty()) {
				if (dep_target.empty())
					throw std::runtime_error("--depfile requires --dep-target");
				write_depfile(depfile, dep_target, dependencies);
			}
			return 0;
		}

		const bool extraction = command == "extract";
		if ((extraction && (argc != 5 || std::string_view(argv[3]) != "-o")) ||
			(!extraction &&
			 (argc != 3 || (command != "inspect" && command != "list" &&
							command != "verify")))) {
			usage();
			return 2;
		}
		auto	   in	 = input(fs::u8path(argv[2]));
		const auto index = parse(in);
		if (extraction)
			extract(in, index, fs::u8path(argv[4]));
		else if (command == "verify") {
			verify(in, index);
			std::cout << "Verified " << index.size() << " resources\n";
		} else {
			if (command == "inspect")
				std::cout << "BPAK v1, " << index.size() << " resources\n";
			for (const auto &[id, entry]: index) {
				std::cout << id;
				if (command == "inspect")
					std::cout << '\t' << entry.path << '\t' << entry.size
							  << " bytes\t" << entry.offset << "\tCRC32 "
							  << std::hex << entry.checksum << std::dec;
				std::cout << '\n';
			}
		}
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "blah-pak: " << error.what() << '\n';
		return 1;
	}
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv) {
	std::vector<std::string> arguments;
	for (int i = 0; i < argc; ++i)
		arguments.push_back(Blah::Pak::fs::path(argv[i]).u8string());
	return run(arguments);
}
#else
int main(int argc, char **argv) {
	return run({argv, argv + argc});
}
#endif
