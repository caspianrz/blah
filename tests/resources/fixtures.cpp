#include "internal/blah_pak.h"

int main(int argc, char **argv) {
	if (argc != 5)
		return 1;
	using namespace Blah::Pak;
	auto source = input(fs::u8path(argv[1]));
	auto index	= parse(source);
	if (index.empty())
		return 1;
	source.seekg(0);
	const std::string bytes((std::istreambuf_iterator<char>(source)), {});
	auto			  corrupt = bytes;
	corrupt.at(header_size) ^= 1;
	std::ofstream data(fs::u8path(argv[2]), std::ios::binary);
	data << corrupt;
	auto	   traversal = bytes;
	const auto path = traversal.find(index.begin()->second.path, header_size);
	if (path == std::string::npos)
		return 1;
	traversal.replace(path, 3, "../");
	std::ofstream unsafe(fs::u8path(argv[3]), std::ios::binary);
	unsafe << traversal;
	auto invalid = bytes;
	invalid.replace(16, 8, 8, static_cast<char>(0xff));
	std::ofstream bad_index(fs::u8path(argv[4]), std::ios::binary);
	bad_index << invalid;
	return !data || !unsafe || !bad_index;
}
