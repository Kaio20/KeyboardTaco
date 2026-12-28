.PHONY: test probe clean
CXX ?= g++

test:
	$(CXX) -std=c++17 -Wall -Wextra -Wpedantic -Werror -Iinclude tests/test.cpp -o keyboard-taco-test
	./keyboard-taco-test

probe:
	$(MAKE) -C probe

clean:
	rm -f keyboard-taco-test
	$(MAKE) -C probe clean
