CXX ?= g++
WARN = -std=c++17 -Wall -Wextra -Wpedantic -Werror

# Unit tests and differential fuzzing, built with AddressSanitizer and UBSan
test: tests.cpp order_book.hpp flat_order_book.hpp
	$(CXX) $(WARN) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o tests tests.cpp
	./tests

# Throughput and latency benchmark (optimised build, writes bench_results.csv)
bench: bench.cpp order_book.hpp flat_order_book.hpp
	$(CXX) $(WARN) -O2 -o bench bench.cpp
	./bench

clean:
	rm -f tests bench

.PHONY: test bench clean
