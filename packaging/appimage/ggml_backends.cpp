// Built only with SAYLINE_PORTABLE_CPU: load ggml's CPU back ends when the
// program starts. They are looked for next to libggml and nowhere else; ggml's
// own default also searches the current directory.
#include <dlfcn.h>
#include <string>
#include "ggml-backend.h"

namespace {
bool load() {
    ggml_log_set([](ggml_log_level level, const char *text, void *) {
        if (level == GGML_LOG_LEVEL_ERROR) fputs(text, stderr);
    }, nullptr);
    Dl_info info{};
    if (!dladdr(reinterpret_cast<const void *>(&ggml_backend_load_all_from_path), &info) || !info.dli_fname)
        return false;
    std::string directory = info.dli_fname;
    directory.erase(directory.find_last_of('/'));
    ggml_backend_load_all_from_path(directory.c_str());
    return true;
}
}  // namespace

extern "C" const bool sayline_ggml_backends = load();
