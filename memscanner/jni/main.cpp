#include "memscanner.h"

#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::cerr << "Usage: " << argv[0] << " <process_name>\n"
                  << "Example: " << argv[0] << " com.example.ownedapp\n";
        return 2;
    }

    const std::string process_name = argv[1];
    MemoryScanner scanner;

    if (!scanner.attach(process_name)) {
        return 1;
    }

    std::cout << "Attached read-only to process: "
              << process_name << '\n';

    scanner.scan_for_float_arrays(-10000.0F, 10000.0F, 3);
    return 0;
}
