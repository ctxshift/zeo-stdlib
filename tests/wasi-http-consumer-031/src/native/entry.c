#include "command.h"
#include <stdio.h>
#include <stdlib.h>

extern int32_t http_command_main(void);

int32_t zstd_test_wsl_port(void) {
    return getenv("ZEO_TEST_WSL_PORT") != NULL;
}

command_callback_code_t exports_wasi_cli_run_run(void) {
    int32_t code = http_command_main();
    if (code != 0) { fprintf(stderr, "HTTP consumer failed: %d\n", code); abort(); }
    exports_wasi_cli_run_result_void_void_t result = {0};
    exports_wasi_cli_run_run_return(result);
    return COMMAND_CALLBACK_CODE_EXIT;
}

command_callback_code_t exports_wasi_cli_run_run_callback(command_event_t *event) {
    (void)event;
    abort();
}
