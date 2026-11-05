#include "graph.h"
#include <chrono>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) {
    try {
        if (argc != 3) throw std::runtime_error("Usage: graph_convert INPUT OUTPUT.tcsr");
        const auto start = std::chrono::steady_clock::now();
        Graph graph(false);
        graph.loadGraphFromFile(argv[1]);
        graph.storeBinaryCSR(argv[2]);
        graph.printGraphMetaData();
        std::cout << "Binary CSR: " << argv[2] << "\nConversion seconds: "
                  << std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() << std::endl;
    } catch (const std::exception& error) {
        std::cerr << "Conversion error: " << error.what() << std::endl;
        return 1;
    }
}
