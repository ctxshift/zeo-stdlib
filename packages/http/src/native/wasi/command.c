#include "command.h"
#include <stdint.h>
#include <stdlib.h>

// The consumer provides this entry in Zeo; the package owns the WIT callback.
extern int32_t http_command_main(void);

command_callback_code_t exports_wasi_cli_run_run(void) {
    int32_t code = http_command_main();
    if (code != 0) {
        exit(code);
    }
    exports_wasi_cli_run_result_void_void_t result = {0};
    exports_wasi_cli_run_run_return(result);
    return COMMAND_CALLBACK_CODE_EXIT;
}

command_callback_code_t exports_wasi_cli_run_run_callback(command_event_t *event) {
    (void)event;
    abort();
}
