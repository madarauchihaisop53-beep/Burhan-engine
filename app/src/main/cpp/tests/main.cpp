#include "test_framework.hpp"

int main(int argc, char** argv) {
    // Optional name filter: `burhan_tests bridge` runs only matching cases.
    return burhan_test::runAll(argc > 1 ? argv[1] : std::string());
}
