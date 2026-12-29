# Z+ Native Register Allocation

## Implemented

The native backend now has a machine-level allocation API that:

- Separates integer and floating-point virtual register classes
- Uses target ABI register policy
- Assigns deterministic physical-register colors
- Marks spilled values
- Returns spill-slot indexes
- Avoids caller/callee confusion through target register sets
- Calculates frame spill and saved-register requirements

Windows allocation explicitly excludes XMM6-XMM15 from named allocation.
The active executable generator also remains conservative about Windows
named floating temporaries.

## Frame model

`NativeFrame` represents:

- Local and spill bytes
- Saved registers
- Outgoing argument space
- Windows shadow space
- Frame size and alignment

## Remaining work

The allocation result is not yet feeding every instruction reload or spill
into the active emitter. Full CFG live-range splitting, interference
allocation, fixed-register constraints, call-site live ranges, and machine
frame integration are still required.
