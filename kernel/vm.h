#define SBRK_EAGER 1
#define SBRK_LAZY  2
#define USERMEM_SIZE (128 * 1024)

// User virtual address layout (see Notes/lab3/总结.md).
// Address zero stays unmapped so a wild write to NULL faults; the flat user
// image is copied at USER_BASE instead of being linked there.
#define USER_BASE  0x1000L       // user link base; VA 0 stays unmapped
#define USER_LIMIT 0x10000000L   // heap upper bound (256 MiB of VA)
