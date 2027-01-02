# Native Windows x64 GC Roots

## Managed-reference contract

The Windows native runtime uses non-moving, mark-and-sweep storage. Managed
references are tagged handles for strings, arrays, structs, and closures.
Collection validates a handle against the runtime's live-object tables before
marking it; it does not rewrite references.

Managed roots are values whose declared Z+ representation can contain a
managed handle: strings, dynamic arrays, managed structs/classes, and closure
values. Integers, booleans, numbers, raw pointers, fixed-size arrays, and
native-layout aggregate bytes are not roots. A native-layout aggregate may
contain only fields whose types have an explicitly supported root layout;
unsupported managed fields must be rejected rather than silently skipped.

## Safepoints and frame lifetime

A generated frame is a safepoint participant from immediately after its
parameters have been copied into home slots until its matching root-pop on
every normal or exception return. Before an operation that can enter generated
code, foreign code, or a runtime helper, the frame publishes the exact set of
live managed home slots. Runtime allocation and explicit collection may happen
inside those calls.

The current x64 lowering keeps managed SSA values in frame home slots. GPRs
are scratch/argument registers and no managed reference remains register-only
across a call. XMM register allocation is limited to numeric values. During
argument preparation, the caller's homes remain rooted; the callee homes
parameters before its first call. This also keeps caller roots visible while a
same-thread C callback enters Z+.

Runtime arguments and results are transiently held in ABI registers. The
runtime must root any input values that it retains across a possible
collection. A newly allocated result is returned to the generated caller and
stored in its home before another safepoint. A function result remains rooted
in its home while deferred cleanup can call or collect; after the frame pops,
return-register transfer itself cannot safepoint.

## Typed pointers across foreign calls

Native root masks encode provenance rather than a boolean:

- `0` means the slot is not a managed root.
- `1` means the slot contains a managed handle directly.
- `N > 1` means the slot contains a pointer; follow `N - 1` pointer-sized
  slots, then treat the final value as a managed handle.

For example, a Z+ value of type `string*` has mask `2`: its pointer targets a
slot containing a string handle. A `string**` has mask `3`. Pointer chains
whose final pointee is not a managed-reference type remain ordinary raw
pointers and are not scanned. Integers and untyped raw pointers are never
promoted to roots. The same encoding is used for generated stack/global maps,
managed array/struct/closure fields, and `zpg_pushRootsMasked`.

An imported C declaration with a managed pointee is an explicit provenance
contract. For example:

```zplus
extern(microsoft) fn c_get_string_slot(): string*;
extern(microsoft) fn c_replace_string_slot(slot: string*): i32;
```

The corresponding C ABI representation is a pointer to a pointer-sized Z+
handle (for example, `uintptr_t*`). C code must return/pass a valid, aligned
slot address for the entire period in which Z+ may collect. All intermediate
slots in a nested pointer chain must remain valid too. When C writes through
such a pointer, the Z+ caller's live typed pointer remains a root across the
foreign call, so the collector observes the updated slot at any synchronous
collection in that call.

Foreign code retaining a managed handle in C-owned storage must register the
storage address explicitly. Keep both the slot storage and mask bytes alive
while registered, and use a direct mask for a slot containing a handle:

```c
uintptr_t retained = (uintptr_t)zpg_stringCopy("kept");
const uint8_t retained_mask = 1;
zpg_pushRootsMasked(&retained, &retained_mask, 1);
/* Calls into Z+ and synchronous callbacks may collect here. */
zpg_popRoots();
```

Registrations use the runtime's LIFO root stack:
every push must be popped in reverse order, and a C registration created
during a Z+ call must be popped before that generated frame returns. A
registration must not outlive its storage or mask. Unregistered C locals are
not scanned. Asynchronous callbacks and concurrent collection remain
unsupported.

## Tokenized foreign registrations

Foreign code that owns roots independently can use tokenized registration
instead of the LIFO API:

```c
int64_t zpg_registerRoots(
    const uintptr_t* slots, size_t count, uintptr_t* token_out);
int64_t zpg_registerRootsMasked(
    const uintptr_t* slots, const uint8_t* mask, size_t count,
    uintptr_t* token_out);
int64_t zpg_unregisterRoots(uintptr_t token);
```

Both registration calls borrow the slot storage until that token is
unregistered. `zpg_registerRoots` treats every slot as a direct managed
reference. The masked form borrows the mask too and supports direct (`1`) and
indirect (`N > 1`) roots using the same encoding as generated stack maps.
Registrations are visible to collection immediately and remain visible across
synchronous calls and callbacks. Registration does not own, copy, or validate
the lifetime of the foreign storage; the caller must keep every described
slot and intermediate pointer-chain slot valid and correctly aligned until
successful unregistration.

Tokens are opaque nonzero `uintptr_t` values. The runtime assigns them
monotonically and never reuses a token during its lifetime; token-space
exhaustion returns an error rather than wrapping. A token identifies one
registration, not the managed object stored in it. Distinct registrations may
be unregistered in any order and do not affect the legacy LIFO root stack.
The caller must check every status:

- `0`: success.
- `1`: invalid registration arguments (including null required pointers).
- `2`: zero, unknown, stale, or already-unregistered token.
- `3`: token space exhausted.
- `4`: registry allocation or capacity failure.
- `5`: unexpected token collision.

On registration failure, a valid `token_out` is set to zero and the registry
is unchanged. Unregistration failure leaves all active registrations
unchanged. These functions return status codes and do not raise a Z+ runtime
error. The runtime cannot detect a dangling but non-null foreign slot address
or a dangling mask address; such use violates the caller's contract.

For example, two independent C owners can release their roots in either order:

```c
uintptr_t first = (uintptr_t)zpg_stringCopy("first");
uintptr_t second = 0;
uintptr_t first_token = 0;
uintptr_t second_token = 0;
const uint8_t direct = 1;

if (zpg_registerRootsMasked(&first, &direct, 1, &first_token) != 0) {
    /* Handle failure before any operation that may collect. */
    return;
}
second = (uintptr_t)zpg_stringCopy("second");
if (zpg_registerRoots(&second, 1, &second_token) != 0) {
    zpg_unregisterRoots(first_token);
    /* Handle failure before using the unregistered second slot. */
    return;
}

/* Synchronous Z+ calls and callbacks may collect here. */
zpg_unregisterRoots(first_token);
zpg_unregisterRoots(second_token);
```

Every successful registration must eventually be unregistered while its
borrowed memory remains valid. Tokenized roots, legacy LIFO roots, and
compiler-generated stack maps are scanned independently. Asynchronous
callbacks and concurrent registration, unregistration, or collection remain
unsupported.

Pointers to aggregates whose internal managed-reference layout is not
representable by the mask encoding are rejected by native precise-GC
classification. Foreign declarations cannot prove that arbitrary C addresses
are valid; the declaration's managed pointee type and the C lifetime contract
are the required provenance proof.

Deferred arguments and exception-cleanup values are compiler-owned homes.
They remain roots only while their stored values are valid, and are cleared
when the deferred call or cleanup ends. The pending exception global is always
part of the global root set.

## Limits

The collector is non-moving, so root updates are not required. Root ranges and
their stack maps are valid only for synchronous execution on the thread that
registered them; asynchronous foreign callbacks and concurrent native
collection are not supported by the existing runtime.

Any value or aggregate field whose managed-reference status cannot be proven
from its type metadata must cause a native compilation diagnostic if it can
reach a safepoint. An integer or raw pointer must never be conservatively
promoted to a managed reference.

The interpreter currently retains some inner-scope bindings as roots longer
than the native liveness maps. Consequently, `memory.heapObjects()` may differ
between backends after collection at an inner-scope boundary even when
program-visible values remain identical.
