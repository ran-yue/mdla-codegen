/* Shell replay of the same fixed-shape AOT40 pair used by the original app. */
#include "common/aot40/gate.c"

int main(int argc, char **argv) {
    if (argc != 2) return 64;
    const char *dir = argv[1];
    char log_path[1024];
    if (!path(log_path, dir, "pair.log") || !(gate_log = fopen(log_path, "w"))) return 65;
    Api api = {0};
    int rc = openapi(&api, "/system_ext/lib64/libneuronusdk_adapter.mtk.so", 1);
    if (!rc) rc = paired40(&api, dir, "samples.bin", "pair");
    LOG("PHASE_EXIT %d\n", rc);
    if (api.android) dlclose(api.android);
    if (api.lib) dlclose(api.lib);
    fclose(gate_log);
    return rc;
}
