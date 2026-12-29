typedef __int32 int32_t_alias;
typedef int32_t_alias (*callback_i32)(int32_t_alias, int32_t_alias);
typedef int32_t_alias (*callback_i32_five)(
    int32_t_alias,
    int32_t_alias,
    int32_t_alias,
    int32_t_alias,
    int32_t_alias
);
typedef double callback_f64;
typedef callback_f64 (*callback_f64_fn)(callback_f64, callback_f64);
typedef int32_t_alias (*callback_u32_ptr)(unsigned int*);
int _fltused = 0x9875;

__declspec(dllexport) int32_t_alias c_apply_i32(
    callback_i32 callback,
    int32_t_alias left,
    int32_t_alias right
) {
    return callback(left, right);
}

__declspec(dllexport) int32_t_alias c_apply_i32_five(
    callback_i32_five callback,
    int32_t_alias a,
    int32_t_alias b,
    int32_t_alias c,
    int32_t_alias d,
    int32_t_alias e
) {
    return callback(a, b, c, d, e);
}

__declspec(dllexport) callback_f64 c_apply_f64(
    callback_f64_fn callback,
    callback_f64 left,
    callback_f64 right
) {
    return callback(left, right);
}

__declspec(dllexport) int32_t_alias c_apply_u32_ptr(
    callback_u32_ptr callback,
    unsigned int* pointer
) {
    return callback(pointer);
}
