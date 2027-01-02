typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed int i32;
int _fltused = 0x9875;

typedef struct { u8 a; } CAggregate1;
typedef struct { u16 a; } CAggregate2;
typedef struct { u8 a; u16 b; } CAggregate3;
typedef struct { u32 a; } CAggregate4;
typedef struct { u32 a; u8 b; } CAggregate5;
typedef struct { u16 a; u32 b; } CAggregate6;
typedef struct { u32 a; u16 b; u8 c; } CAggregate7;
typedef struct { u64 a; } CAggregate8;
typedef struct { u8 values[9]; } CAggregate9;
typedef struct { u8 values[10]; } CAggregate10;
typedef struct { u8 values[11]; } CAggregate11;
typedef struct { u8 values[12]; } CAggregate12;
typedef struct { u8 values[13]; } CAggregate13;
typedef struct { u8 values[14]; } CAggregate14;
typedef struct { u8 values[15]; } CAggregate15;
typedef struct { u8 values[16]; } CAggregate16;
typedef struct { u64 values[3]; } CAggregate24;
typedef struct { u64 values[4]; } CAggregate32;
typedef struct { u64 values[8]; } CAggregate64;
typedef struct { u64 values[16]; } CAggregate128;
typedef struct { u32 a; u32 b; } CInner;
typedef struct { CInner inner; u64 tail; } CNested;
typedef struct { u64* address; u32 value; } CPointer;
typedef struct { u8 values[9]; } CArray9;
typedef struct { u64 values[3]; } CArray24;
typedef struct { u32 count; double ratio; } CMixed;
#pragma pack(push, 1)
typedef struct { u32 a; u8 b; } CPacked;
#pragma pack(pop)
__declspec(align(16)) typedef struct { u64 a; } CAligned;

typedef CAggregate8 (*Aggregate8Callback)(CAggregate8);
typedef CAggregate24 (*Aggregate24Callback)(CAggregate24);
typedef CAggregate24 (*MixedCallback)(
    CAggregate5, i32, double, i32, CArray24, CArray9, CNested, CPointer);

extern CAggregate8 zplus_make_aggregate8(void);
extern CAggregate24 zplus_make_aggregate24(void);
extern CAggregate1 zplus_make_aggregate1(void);
extern CAggregate5 zplus_make_aggregate5(void);
extern CAggregate8 zplus_callback_aggregate8(CAggregate8);
extern CAggregate24 zplus_callback_aggregate24(CAggregate24);
extern CAggregate24 zplus_take_mixed(
    CAggregate5, i32, double, i32, CArray24, CArray9, CNested, CPointer);
extern CMixed zplus_make_mixed(void);

__declspec(dllexport) CAggregate1 c_make_aggregate1(void) {
    CAggregate1 result = {1};
    return result;
}

__declspec(dllexport) CAggregate2 c_make_aggregate2(void) {
    CAggregate2 result = {2};
    return result;
}

__declspec(dllexport) CAggregate3 c_make_aggregate3(void) {
    CAggregate3 result = {3, 4};
    return result;
}

__declspec(dllexport) CAggregate4 c_make_aggregate4(void) {
    CAggregate4 result = {4};
    return result;
}

__declspec(dllexport) CAggregate5 c_make_aggregate5(void) {
    CAggregate5 result = {5, 6};
    return result;
}

__declspec(dllexport) CAggregate6 c_make_aggregate6(void) {
    CAggregate6 result = {6, 7};
    return result;
}

__declspec(dllexport) CAggregate7 c_make_aggregate7(void) {
    CAggregate7 result = {7, 8, 9};
    return result;
}

__declspec(dllexport) CAggregate8 c_make_aggregate8(void) {
    CAggregate8 result = {10};
    return result;
}

__declspec(dllexport) CAggregate9 c_make_aggregate9(void) {
    CAggregate9 result = {{11, 12, 13, 14, 15, 16, 17, 18, 19}};
    return result;
}

__declspec(dllexport) CAggregate10 c_make_aggregate10(void) {
    CAggregate10 result = {{20, 21, 22, 23, 24, 25, 26, 27, 28, 29}};
    return result;
}

__declspec(dllexport) CAggregate11 c_make_aggregate11(void) {
    CAggregate11 result = {{30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40}};
    return result;
}

__declspec(dllexport) CAggregate12 c_make_aggregate12(void) {
    CAggregate12 result = {{41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52}};
    return result;
}

__declspec(dllexport) CAggregate13 c_make_aggregate13(void) {
    CAggregate13 result = {{53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 64, 65}};
    return result;
}

__declspec(dllexport) CAggregate14 c_make_aggregate14(void) {
    CAggregate14 result = {{66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79}};
    return result;
}

__declspec(dllexport) CAggregate15 c_make_aggregate15(void) {
    CAggregate15 result = {{80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 91, 92, 93, 94}};
    return result;
}

__declspec(dllexport) CAggregate16 c_make_aggregate16(void) {
    CAggregate16 result = {{95, 96, 97, 98, 99, 100, 101, 102,
                             103, 104, 105, 106, 107, 108, 109, 110}};
    return result;
}

__declspec(dllexport) CAggregate24 c_make_aggregate24(void) {
    CAggregate24 result = {{13, 14, 15}};
    return result;
}

__declspec(dllexport) CAggregate32 c_make_aggregate32(void) {
    CAggregate32 result = {{16, 17, 18, 19}};
    return result;
}

__declspec(dllexport) CAggregate64 c_make_aggregate64(void) {
    CAggregate64 result = {{20, 21, 22, 23, 24, 25, 26, 27}};
    return result;
}

__declspec(dllexport) CAggregate128 c_make_aggregate128(void) {
    CAggregate128 result = {{28, 29, 30, 31, 32, 33, 34, 35,
                             36, 37, 38, 39, 40, 41, 42, 43}};
    return result;
}

__declspec(dllexport) CNested c_make_nested(void) {
    CNested result;
    result.inner.a = 44;
    result.inner.b = 45;
    result.tail = 46;
    return result;
}

__declspec(dllexport) CPointer c_make_pointer(u32 value) {
    CPointer result;
    result.address = (u64*)0;
    result.value = value;
    return result;
}

__declspec(dllexport) CPacked c_make_packed(void) {
    CPacked result = {91, 92};
    return result;
}

__declspec(dllexport) CPacked c_take_packed(CPacked value, i32 extra) {
    CPacked result = value;
    result.a += (u32)extra;
    result.b += (u8)extra;
    return result;
}

__declspec(dllexport) CAligned c_make_aligned(void) {
    CAligned result = {93};
    return result;
}

__declspec(dllexport) CAligned c_take_aligned(CAligned value, i32 extra) {
    CAligned result = value;
    result.a += (u64)extra;
    return result;
}

__declspec(dllexport) CMixed c_make_mixed(void) {
    CMixed result = {130, 1.25};
    return result;
}

__declspec(dllexport) CMixed c_take_mixed(CMixed value, i32 extra, double scale) {
    CMixed result = value;
    result.count += (u32)extra;
    result.ratio = value.ratio * scale;
    return result;
}

__declspec(dllexport) CMixed c_from_zplus_mixed(void) {
    CMixed result = zplus_make_mixed();
    result.count += 1;
    result.ratio += 0.5;
    return result;
}

__declspec(dllexport) CMixed c_from_zplus_mixed_field(void) {
    CMixed result = zplus_make_mixed();
    result.count += 1;
    result.ratio += 0.5;
    return result;
}

__declspec(dllexport) u32 c_take_array9(
    CArray9 value, i32 extra, double scale, i32 tail) {
    return value.values[0] + value.values[8] + (u32)extra +
        (u32)scale + (u32)tail;
}

__declspec(dllexport) CNested c_take_nested(
    CNested value, i32 extra, double scale, i32 tail) {
    CNested result = value;
    result.inner.a += (u32)extra;
    result.inner.b += (u32)(scale * tail);
    result.tail += (u64)tail;
    return result;
}

__declspec(dllexport) CPointer c_take_pointer(
    CPointer value, i32 extra, CPointer other) {
    CPointer result = value;
    result.value = value.value + (u32)extra + other.value;
    return result;
}

__declspec(dllexport) CAggregate8 c_take_aggregate8(
    CAggregate8 value, i32 extra, double scale, i32 tail) {
    CAggregate8 result;
    result.a = value.a + (u64)extra;
    return result;
}

__declspec(dllexport) CAggregate24 c_take_aggregate24(
    CAggregate24 value, i32 extra, double scale) {
    CAggregate24 result;
    result.values[0] = value.values[0] + (u64)extra;
    result.values[1] = value.values[1] + (u64)(scale * 2.0);
    result.values[2] = value.values[2] + (u64)(scale * 3.0);
    return result;
}

__declspec(dllexport) CAggregate24 c_take_many_mixed(
    CAggregate5 first,
    i32 extra,
    double scale,
    i32 tail,
    CArray24 wide,
    CArray9 array,
    CNested nested,
    CPointer pointer) {
    CAggregate24 result;
    result.values[0] = first.a + extra + wide.values[0];
    result.values[1] = first.b + (u64)scale + array.values[8] +
        nested.inner.a + pointer.value;
    result.values[2] = tail + wide.values[2] + nested.tail;
    return result;
}

__declspec(dllexport) CAggregate24 c_apply_mixed(
    MixedCallback callback,
    CAggregate5 first,
    i32 extra,
    double scale,
    i32 tail,
    CArray24 wide,
    CArray9 array,
    CNested nested,
    CPointer pointer) {
    return callback(first, extra, scale, tail, wide, array, nested, pointer);
}

__declspec(dllexport) CAggregate24 c_from_zplus_many_mixed(void) {
    CAggregate5 first = {70, 71};
    CArray24 wide = {{80, 81, 82}};
    CArray9 array = {{1, 2, 3, 4, 5, 6, 7, 8, 9}};
    CNested nested = {{21, 22}, 23};
    CPointer pointer = {(u64*)0, 24};
    return zplus_take_mixed(first, 5, 2.0, 7, wide, array, nested, pointer);
}

__declspec(dllexport) CAggregate8 c_from_zplus(void) {
    CAggregate8 result = zplus_make_aggregate8();
    result.a += 1;
    return result;
}

__declspec(dllexport) CAggregate1 c_from_zplus1(void) {
    CAggregate1 result = zplus_make_aggregate1();
    result.a += 1;
    return result;
}

__declspec(dllexport) CAggregate5 c_from_zplus5(void) {
    CAggregate5 result = zplus_make_aggregate5();
    result.a += 1;
    result.b += 1;
    return result;
}

__declspec(dllexport) CAggregate24 c_large_from_zplus(void) {
    CAggregate24 result = zplus_make_aggregate24();
    result.values[0] += 1;
    result.values[1] += 2;
    result.values[2] += 3;
    return result;
}

__declspec(dllexport) CAggregate8 c_apply_aggregate8(
    Aggregate8Callback callback, CAggregate8 value) {
    return callback(value);
}

__declspec(dllexport) CAggregate24 c_apply_aggregate24(
    Aggregate24Callback callback, CAggregate24 value) {
    return callback(value);
}
