/* Must NOT pack (ctest applet_pack_rejects_rodata_pointer): a pointer table
 * forced into read-only data holds a link-time address, which nothing can fix
 * up in flash. Without -msep-data's .data.rel.ro it would point into nowhere. */
#include <neo/applet.h>
#include <neo/syscalls.h>

NEO_APPLET(0xFF7E, "Bad rodata", "packer test", 1, 0);

static const char text[] = "pointer target";
static const char other[] = "another target";
const char *const table[] __attribute__((section(".rodata.table"))) = {text, other};

void ProcessMessage(uint32_t message, uint32_t param, uint32_t *status) {
    (void)message;
    *status = 0;
    PutStringRaw(table[param & 1]); /* a run-time index keeps the table */
}
