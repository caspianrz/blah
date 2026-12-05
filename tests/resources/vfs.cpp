#include <blah_resource_manager.h>

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
	namespace fs = std::filesystem;

	void check(bool condition, const char *message) {
		if (!condition)
			throw std::runtime_error(message);
	}

	template<class Action>
	void rejects(Action action) {
		bool rejected = false;
		try {
			action();
		} catch (const std::runtime_error &) {
			rejected = true;
		}
		check(rejected, "Expected rejection");
	}

	void write(const fs::path &path, const std::string &value) {
		std::ofstream out(path, std::ios::binary);
		out << value;
		check(bool(out), "Could not write fixture");
	}

	struct Text {
		std::string value;
	};

	auto decode(Blah::Stream &stream, const std::string &path) {
		auto result = std::make_shared<Text>();
		result->value.resize(stream.length());
		check(stream.read(result->value.data(), result->value.size()) ==
				  result->value.size(),
			  "Short read");
		check(path == "ui/icons/settings.txt", "Loader lost the original path");
		return result;
	}

	class BorrowingProvider : public Blah::ResourceProvider {
	  public:
		std::vector<Blah::ResourceFile> files() const override {
			return {{"builtin.txt", "builtin.txt", bytes.size()}};
		}
		std::unique_ptr<Blah::Stream>
		open(const Blah::ResourceFile &) const override {
			return std::make_unique<Blah::MemoryStream>(bytes.data(),
														bytes.size());
		}

	  private:
		std::vector<Blah::u8> bytes{'o', 'k'};
	};
} // namespace

int main(int argc, char **argv) {
	try {
		check(argc == 4,
			  "Expected an asset directory, archive and corrupt archive");
		const auto			  root = fs::u8path(argv[1]);
		const std::string	  path = "@assets/ui.icons.settings.txt";
		Blah::ResourceManager resources;
		auto				 &vfs	= resources.filesystem();
		auto				  loose = vfs.mount_directory("@assets", argv[1]);
		const auto			  directory_file = vfs.resolve(path);
		check(directory_file.metadata().path == "ui/icons/settings.txt",
			  "Nested path lost");
		check(directory_file.metadata().size == 8, "Unexpected metadata size");
		check(!vfs.exists("@assets/UI.icons.settings.txt"),
			  "Identifier case was ignored");
		check(!vfs.exists("@other/ui.icons.settings.txt"),
			  "Namespaces were ignored");
		auto first = resources.load<Text>(path, "original", decode);
		check(first == resources.load<Text>(path, "original", decode),
			  "Cache miss");
		check(first != resources.load<Text>(path, "other", decode),
			  "Parameters ignored");
		auto archive = vfs.mount_archive("@assets", argv[2], 10);
		check(vfs.resolve(path).mount_id() == archive, "Priority ignored");
		check(vfs.resolve(path).read_text() == directory_file.read_text(),
			  "Providers differ");
		auto second = resources.load<Text>(path, "original", decode);
		check(second != first && second->value == first->value,
			  "Provider cache keys collided");
		check(vfs.files().size() == 1, "Overridden resource listed twice");

		auto stream = vfs.open(path);
#ifndef BLAH_NO_THREADING
		auto prepared = resources.load_async(path);
#endif
		check(vfs.unmount(archive), "Unmount failed");
		char tail[4];
		check(stream->seek(4) == 4 && stream->read(tail, 4) == 4 &&
				  std::string(tail, 4) == "inal",
			  "Open archive stream failed after unmount");
#ifndef BLAH_NO_THREADING
		check(resources.finish<Text>(prepared.get(), "original", decode) ==
				  second,
			  "Async lost resolved identity");
#endif
		check(resources.load<Text>(path, "original", decode) == first,
			  "Override changed base cache");

		write(root / "ui/icons/settings.txt", "updated");
		loose = vfs.refresh_directory(loose);
		check(resources.load<Text>(path, "original", decode)->value ==
				  "updated",
			  "Refresh gave stale data");
		check(first->value == "original", "Refresh invalidated old ownership");
		const auto equal = vfs.mount_archive("assets", argv[2]);
		check(vfs.resolve(path).mount_id() == equal,
			  "Latest equal-priority mount did not win");
		check(vfs.unmount("assets") == 2,
			  "Namespace unmount did not clear all providers");

		std::ifstream	  in(argv[2], std::ios::binary);
		std::vector<char> image((std::istreambuf_iterator<char>(in)), {});
		vfs.mount_memory("assets", image.data(), image.size());
		image.clear();
		check(vfs.resolve(path).read_text() == "original",
			  "Embedded archive mismatch");
		vfs.mount_archive("corrupt", argv[3]);
		rejects([&] { vfs.open("@corrupt/ui.icons.settings.txt"); });
		write(root / "ui.icons.settings.txt", "collision");
		rejects([&] { vfs.mount_directory("collision", argv[1]); });

		vfs.mount("custom", std::make_shared<BorrowingProvider>());
		auto borrowed = vfs.open("@custom/builtin.txt");
		vfs.unmount("custom");
		char text[2];
		check(borrowed->read(text, 2) == 2 && std::string(text, 2) == "ok",
			  "Custom ownership lost");
		return 0;
	} catch (const std::exception &error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
