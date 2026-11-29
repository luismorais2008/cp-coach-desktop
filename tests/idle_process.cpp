// Stands in for an AI agent in the tests: it only waits to be terminated.
#include <unistd.h>

int main() {
    for (;;) ::pause();
}
