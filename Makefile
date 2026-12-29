.PHONY: test test-setup probe clean
CXX ?= g++

test:
	$(CXX) -std=c++17 -Wall -Wextra -Wpedantic -Werror -Iinclude tests/test.cpp -o keyboard-taco-test
	./keyboard-taco-test

test-setup:
	$(CC) -std=c11 -Wall -Wextra -Wpedantic -Werror -Iprobe tests/setup_ini_test.c probe/setup_ini.c -o keyboard-taco-setup-test
	./keyboard-taco-setup-test

probe:
	$(MAKE) -C probe

clean:
	rm -f keyboard-taco-test
	rm -f keyboard-taco-setup-test
	$(MAKE) -C probe clean
