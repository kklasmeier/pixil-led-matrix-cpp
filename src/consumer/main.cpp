// pixil-consumer — native LED consumer (ADR-001 / ADR-002).
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

#include "consumer/api.h"
#include "consumer/loop.h"
#include "consumer/matrix.h"

using namespace pixil::consumer;

namespace {

void usage(std::ostream& out) {
    out << "pixil-consumer — native LED consumer (ADR-001)\n"
           "  Spawned by pixil with fds 3/4/5 inherited. Do not run by hand unless debugging.\n"
           "  --headless              in-memory canvas; no GPIO\n"
           "  --record FILE           JSONL of executed commands / markers\n"
           "  --inbox-capacity N      max queued frames (default 20000)\n"
           "  --inbox-bytes N         max queued payload bytes (default 67108864)\n"
           "  --blackout              one-shot hardware blackout (no pipes; emergency path)\n"
           "  --help\n";
}

int run_blackout() {
    try {
        auto surface = make_hardware_matrix();
        surface->fill(0, 0, 0);
        surface->swap();
        surface->fill(0, 0, 0);
        surface->swap();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[pixil-consumer] blackout failed: " << e.what() << "\n";
        return 1;
    }
}

}  // namespace

int main(int argc, char** argv) {
    ConsumerOptions opts;
    bool blackout = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--help" || a == "-h") {
            usage(std::cout);
            return 0;
        } else if (a == "--headless") {
            opts.headless = true;
        } else if (a == "--blackout") {
            blackout = true;
        } else if (a == "--record") {
            if (i + 1 >= argc) {
                std::cerr << "pixil-consumer: --record needs a path\n";
                return 2;
            }
            opts.record_path = argv[++i];
        } else if (a == "--inbox-capacity") {
            if (i + 1 >= argc) {
                std::cerr << "pixil-consumer: --inbox-capacity needs a value\n";
                return 2;
            }
            const long long n = std::atoll(argv[++i]);
            if (n <= 0) {
                std::cerr << "pixil-consumer: --inbox-capacity must be > 0\n";
                return 2;
            }
            opts.inbox_capacity = static_cast<size_t>(n);
        } else if (a == "--inbox-bytes") {
            if (i + 1 >= argc) {
                std::cerr << "pixil-consumer: --inbox-bytes needs a value\n";
                return 2;
            }
            const long long n = std::atoll(argv[++i]);
            if (n <= 0) {
                std::cerr << "pixil-consumer: --inbox-bytes must be > 0\n";
                return 2;
            }
            opts.inbox_byte_capacity = static_cast<size_t>(n);
        } else {
            std::cerr << "pixil-consumer: unknown option " << a << "\n";
            usage(std::cerr);
            return 2;
        }
    }

    if (blackout) return run_blackout();

    for (int fd : {3, 4, 5}) {
        if (::fcntl(fd, F_GETFD) < 0) {
            std::cerr << "[pixil-consumer] fd " << fd
                      << " not open; must be spawned by the native producer\n";
            return 2;
        }
    }

    signal(SIGINT, SIG_IGN);
    signal(SIGPIPE, SIG_DFL);

    try {
        std::unique_ptr<MatrixSurface> surface =
            opts.headless ? make_headless_matrix() : make_hardware_matrix();
        MatrixApi api(std::move(surface));
        int rc = run_consumer(api, opts);
        api.cleanup();
        return rc;
    } catch (const std::exception& e) {
        std::cerr << "[pixil-consumer] fatal: " << e.what() << "\n";
        return 1;
    }
}
