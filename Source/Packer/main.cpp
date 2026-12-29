#include "Packer/Packer.hpp"

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "PiPacker - Pi Engine Archive Tool (.pipak v2, zlib)\n"
                  << "Usage:\n"
                  << "  PiPacker pack <output.pipak> <file1> [file2 ...]\n"
                  << "  PiPacker list <archive.pipak>\n"
                  << "  PiPacker unpack <archive.pipak> <dest_dir>\n";
        return 1;
    }

    const std::string command = argv[1];
    std::string error;

    if (command == "pack") {
        if (argc < 4) {
            std::cerr << "Error: pack requires output archive path and at least one input file.\n";
            return 1;
        }
        const std::string outputPath = argv[2];
        std::vector<Pi::PakInputFile> inputs;
        for (int i = 3; i < argc; ++i) {
            inputs.push_back({argv[i], ""});
        }
        if (!Pi::Packer::PackFiles(inputs, outputPath, error)) {
            std::cerr << "Pack failed: " << error << "\n";
            return 1;
        }
        std::cout << "Packed " << inputs.size() << " file(s) into " << outputPath << " (zlib)\n";
        return 0;
    }

    if (command == "list") {
        std::vector<Pi::PakEntryInfo> entries;
        if (!Pi::Packer::ListArchive(argv[2], entries, error)) {
            std::cerr << "List failed: " << error << "\n";
            return 1;
        }
        for (const auto& entry : entries) {
            const char* method = (entry.compression == Pi::PakCompression::ZlibDeflate) ? "ZLIB" : "RAW ";
            const double ratio = (entry.uncompressedSize > 0)
                ? (100.0 * static_cast<double>(entry.compressedSize) / static_cast<double>(entry.uncompressedSize))
                : 100.0;
            std::printf("%10llu -> %10llu (%5.1f%%)  %s  0x%08X  %s\n",
                static_cast<unsigned long long>(entry.uncompressedSize),
                static_cast<unsigned long long>(entry.compressedSize),
                ratio,
                method,
                entry.crc32,
                entry.virtualPath.c_str());
        }
        return 0;
    }

    if (command == "unpack") {
        if (argc < 4) {
            std::cerr << "Error: unpack requires archive path and destination directory.\n";
            return 1;
        }
        if (!Pi::Packer::UnpackArchive(argv[2], argv[3], error)) {
            std::cerr << "Unpack failed: " << error << "\n";
            return 1;
        }
        std::cout << "Extracted " << argv[2] << " to " << argv[3] << "\n";
        return 0;
    }

    std::cerr << "Unknown command: " << command << "\n";
    return 1;
}
