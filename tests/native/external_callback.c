typedef unsigned __int64 uintptr_t;
typedef unsigned __int64 size_t;
typedef unsigned char uint8_t;
typedef __int64 int64_t;

extern __declspec(dllimport) const char* zpg_stringCopy(const char* value);
extern __declspec(dllimport) int64_t zpg_pushRootsMasked(
    const uintptr_t* slots,
    const uint8_t* mask,
    size_t count
);
extern __declspec(dllimport) int64_t zpg_popRoots(void);
extern __declspec(dllimport) int64_t zpg_registerRoots(
    const uintptr_t* slots,
    size_t count,
    uintptr_t* token
);
extern __declspec(dllimport) int64_t zpg_registerRootsMasked(
    const uintptr_t* slots,
    const uint8_t* mask,
    size_t count,
    uintptr_t* token
);
extern __declspec(dllimport) int64_t zpg_unregisterRoots(uintptr_t token);
extern __declspec(dllimport) uintptr_t zpg_arrayCreate(
    const uintptr_t* elements,
    size_t count,
    const uint8_t* reference_mask
);
extern __declspec(dllimport) int64_t zpg_memory_collect(void);
extern __declspec(dllimport) int64_t zpg_memory_heapObjects(void);

typedef __int32 int32_t_alias;
typedef int32_t_alias (*callback_i32)(int32_t_alias, int32_t_alias);
typedef int32_t_alias (*callback_i32_five)(
    int32_t_alias,
    int32_t_alias,
    int32_t_alias,
    int32_t_alias,
    int32_t_alias
);
typedef int32_t_alias (*callback_string)(const char*);
typedef double callback_f64;
typedef callback_f64 (*callback_f64_fn)(callback_f64, callback_f64);
typedef int32_t_alias (*callback_u32_ptr)(unsigned int*);
typedef int32_t_alias (*callback_gc_slot)(uintptr_t*);
typedef int32_t_alias (*callback_nested_gc_slot)(
    callback_gc_slot,
    uintptr_t*
);
int _fltused = 0x9875;

static uintptr_t gc_slot;
static const uint8_t gc_slot_root_mask = 1;
static int gc_slot_registered;
static uintptr_t transient_gc_slot;
static const uint8_t transient_gc_slot_root_mask = 1;

__declspec(dllexport) uintptr_t* c_get_transient_gc_slot(void) {
    transient_gc_slot =
        (uintptr_t)zpg_stringCopy("transient-initial");
    if (zpg_pushRootsMasked(
            &transient_gc_slot, &transient_gc_slot_root_mask, 1) != 0) {
        return 0;
    }
    const int64_t collection_status = zpg_memory_collect();
    const int64_t pop_status = zpg_popRoots();
    if (collection_status != 0 || pop_status != 0) return 0;
    return &transient_gc_slot;
}

__declspec(dllexport) int32_t_alias c_replace_transient_gc_slot(
    uintptr_t* slot
) {
    if (!slot) return -1;
    *slot = (uintptr_t)zpg_stringCopy("indirect-only");
    return zpg_memory_collect() == 0 ? 0 : -1;
}

__declspec(dllexport) uintptr_t* c_get_gc_slot(void) {
    if (!gc_slot_registered) {
        gc_slot = (uintptr_t)zpg_stringCopy("foreign-initial");
        if (zpg_pushRootsMasked(
                &gc_slot, &gc_slot_root_mask, 1) != 0) {
            return 0;
        }
        gc_slot_registered = 1;
    }
    if (zpg_memory_collect() != 0) return 0;
    return &gc_slot;
}

__declspec(dllexport) int32_t_alias c_replace_gc_slot(uintptr_t* slot) {
    if (!slot) return -1;
    *slot = (uintptr_t)zpg_stringCopy("foreign-updated");
    return zpg_memory_collect() == 0 ? 0 : -1;
}

__declspec(dllexport) int32_t_alias c_apply_gc_slot(
    callback_gc_slot callback,
    uintptr_t* slot
) {
    return callback(slot);
}

static double decode_runtime_number(int64_t encoded) {
    union {
        int64_t integer;
        double number;
    } value;
    value.integer = encoded;
    return value.number;
}

__declspec(dllexport) int32_t_alias c_run_token_root_tests(
    callback_gc_slot callback,
    callback_nested_gc_slot nested_callback
) {
    const uint8_t direct_mask = 1;
    const uint8_t indirect_mask = 2;
    const uint8_t no_root_mask = 0;
    uintptr_t first = 0;
    uintptr_t second = 0;
    uintptr_t indirect_slot = (uintptr_t)&second;
    uintptr_t first_token = 0;
    uintptr_t second_token = 0;
    uintptr_t third_token = 0;
    uintptr_t integer_token = 0;
    uintptr_t stale_first_token = 0;
    uintptr_t invalid_token = 99;
    int legacy_root_pushed = 0;
    int32_t_alias result = 0;

    if (!callback || !nested_callback) return 1;
    if (zpg_registerRootsMasked(
            0, &direct_mask, 1, &invalid_token) != 1 ||
        invalid_token != 0) {
        return 2;
    }
    invalid_token = 99;
    if (zpg_registerRootsMasked(
            &first, 0, 1, &invalid_token) != 1 ||
        invalid_token != 0) {
        return 3;
    }
    if (zpg_registerRoots(&first, 1, 0) != 1 ||
        zpg_unregisterRoots(0) != 2) {
        return 4;
    }

    {
        const uintptr_t integer_payload =
            (uintptr_t)zpg_stringCopy("integer-token-payload");
        const double before_collection =
            decode_runtime_number(zpg_memory_heapObjects());
        if (zpg_registerRootsMasked(
                &integer_payload, &no_root_mask, 1, &integer_token) != 0 ||
            zpg_memory_collect() != 0 ||
            decode_runtime_number(zpg_memory_heapObjects()) >=
                before_collection ||
            zpg_unregisterRoots(integer_token) != 0) {
            result = 18;
            goto cleanup;
        }
        integer_token = 0;
    }

    first = (uintptr_t)zpg_stringCopy("token-root-a");
    if (zpg_registerRoots(&first, 1, &first_token) != 0 ||
        first_token == 0) {
        return 5;
    }
    second = (uintptr_t)zpg_stringCopy("token-root-b");
    if (zpg_registerRootsMasked(
            &indirect_slot, &indirect_mask, 1, &second_token) != 0 ||
        second_token == 0 || second_token == first_token) {
        result = 6;
        goto cleanup;
    }

    {
        uintptr_t legacy = (uintptr_t)zpg_stringCopy("legacy-root");
        if (zpg_pushRootsMasked(&legacy, &direct_mask, 1) != 0) {
            result = 7;
            goto cleanup;
        }
        legacy_root_pushed = 1;
        if (zpg_memory_collect() != 0 || zpg_popRoots() != 0) {
            result = 8;
            goto cleanup;
        }
        legacy_root_pushed = 0;
    }

    if (callback(&first) != 1) {
        result = 9;
        goto cleanup;
    }
    if (nested_callback(callback, &second) != 1) {
        result = 19;
        goto cleanup;
    }
    if (zpg_memory_collect() != 0) {
        result = 20;
        goto cleanup;
    }

    {
        const double before_release =
            decode_runtime_number(zpg_memory_heapObjects());
        if (zpg_unregisterRoots(first_token) != 0) {
            result = 10;
            goto cleanup;
        }
        stale_first_token = first_token;
        first_token = 0;
        if (zpg_memory_collect() != 0 ||
            decode_runtime_number(zpg_memory_heapObjects()) >=
                before_release ||
            zpg_unregisterRoots(stale_first_token) != 2) {
            result = 11;
            goto cleanup;
        }
    }

    first = (uintptr_t)zpg_stringCopy("token-root-c");
    if (zpg_registerRootsMasked(
            &first, &direct_mask, 1, &third_token) != 0 ||
        third_token == 0 || third_token == stale_first_token ||
        third_token == second_token ||
        zpg_unregisterRoots(stale_first_token) != 2) {
        result = 12;
        goto cleanup;
    }
    if (callback(&first) != 1 || callback(&second) != 1) {
        result = 13;
        goto cleanup;
    }

    {
        const double before_release =
            decode_runtime_number(zpg_memory_heapObjects());
        if (zpg_unregisterRoots(second_token) != 0) {
            result = 14;
            goto cleanup;
        }
        second_token = 0;
        if (zpg_memory_collect() != 0 ||
            decode_runtime_number(zpg_memory_heapObjects()) >=
                before_release ||
            zpg_unregisterRoots(0) != 2 ||
            callback(&first) != 1) {
            result = 15;
            goto cleanup;
        }
    }

    {
        const double before_release =
            decode_runtime_number(zpg_memory_heapObjects());
        if (zpg_unregisterRoots(third_token) != 0) {
            result = 16;
            goto cleanup;
        }
        third_token = 0;
        first = 0;
        if (zpg_memory_collect() != 0 ||
            decode_runtime_number(zpg_memory_heapObjects()) >=
                before_release) {
            result = 17;
            goto cleanup;
        }
    }

cleanup:
    if (legacy_root_pushed) zpg_popRoots();
    if (integer_token) zpg_unregisterRoots(integer_token);
    if (first_token) zpg_unregisterRoots(first_token);
    if (second_token) zpg_unregisterRoots(second_token);
    if (third_token) zpg_unregisterRoots(third_token);
    zpg_memory_collect();
    return result;
}

__declspec(dllexport) int32_t_alias c_release_gc_slot(void) {
    if (!gc_slot_registered) return -1;
    gc_slot = 0;
    const int64_t collection_status = zpg_memory_collect();
    const int64_t pop_status = zpg_popRoots();
    gc_slot_registered = 0;
    return collection_status == 0 && pop_status == 0 ? 0 : -1;
}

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

__declspec(dllexport) int32_t_alias c_apply_string(
    callback_string callback,
    const char* value
) {
    return callback(value);
}

__declspec(dllexport) uintptr_t c_make_numeric_array_with_string_bits(void) {
    uintptr_t string_value = (uintptr_t)zpg_stringCopy("numeric-payload-only");
    const uint8_t root_mask = 1;
    if (zpg_pushRootsMasked(&string_value, &root_mask, 1) != 0) {
        return 0;
    }

    const uint8_t value_mask = 0;
    const uintptr_t array = zpg_arrayCreate(
        &string_value, 1, &value_mask);
    if (zpg_popRoots() != 0) {
        return 0;
    }
    return array;
}
