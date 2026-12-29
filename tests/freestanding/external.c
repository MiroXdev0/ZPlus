long c_add(long left, long right) {
    return left + right;
}

static long zero_initialized_global;
static unsigned char allocator_region[128];
static unsigned long allocator_cursor;

long c_read_global(void) {
    return zero_initialized_global;
}

void c_write_global(long value) {
    zero_initialized_global = value;
}

unsigned char *c_allocator_region(void) {
    return allocator_region;
}

unsigned long *c_allocator_cursor(void) {
    return &allocator_cursor;
}

typedef long (*callback)(long, long);

long c_apply(callback function, long left, long right) {
    return function(left, right);
}
