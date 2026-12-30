#include "common.hpp"

using namespace geode::prelude;

// Longer numbers might not fit
#define MAX_INTEGER_DIGITS 9

// As long as both parts of the division are exact, the result is rounded the same way as the original
#define MAX_DECIMAL_DIGITS 15

static bool isDigit(char ch) {
    return ch >= '0' && ch <= '9';
}

/*
    A level is a long text with millions of numbers in it. The functions the game reads them with
    support a lot of formats that are never used in levels. Everything unusual still goes to these.
*/
static int parseInteger(const char* text) {
    bool isNegative = *text == '-';
    auto digits = text + isNegative;

    u32 value = 0;
    i32 count = 0;
    for (; count <= MAX_INTEGER_DIGITS && isDigit(digits[count]); count++)
        value = value * 10 + (digits[count] - '0');

    if (count == 0 || count > MAX_INTEGER_DIGITS)
        return std::atoi(text);

    return isNegative ? -(i32)value : (i32)value;
}

static double parseDecimal(const char* text) {
    static constexpr double POWERS_OF_TEN[MAX_DECIMAL_DIGITS + 1] = {
        1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15
    };

    bool isNegative = *text == '-';
    auto ch = text + isNegative;

    if (!isDigit(*ch))
        return std::atof(text);

    u64 value = 0;
    i32 count = 0, decimals = 0;

    for (; count <= MAX_DECIMAL_DIGITS && isDigit(*ch); ch++, count++)
        value = value * 10 + (*ch - '0');

    if (*ch == '.') {
        for (ch++; count <= MAX_DECIMAL_DIGITS && isDigit(*ch); ch++, count++, decimals++)
            value = value * 10 + (*ch - '0');
    }

    if (*ch != '\0' || count > MAX_DECIMAL_DIGITS)
        return std::atof(text);

    double result = (double)value / POWERS_OF_TEN[decimals];
    return isNegative ? -result : result;
}

// Where the game keeps the address of a function from another library
static void** findImport(const char* name) {
    auto start  = (u8*)base::get();
    auto header = (IMAGE_NT_HEADERS*)(start + ((IMAGE_DOS_HEADER*)start)->e_lfanew);
    auto table  = header->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;

    for (auto library = (IMAGE_IMPORT_DESCRIPTOR*)(start + table); library->Name; library++) {
        auto names     = (IMAGE_THUNK_DATA*)(start + library->OriginalFirstThunk);
        auto addresses = (IMAGE_THUNK_DATA*)(start + library->FirstThunk);

        for (; library->OriginalFirstThunk && names->u1.AddressOfData; names++, addresses++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
                continue;

            auto import = (IMAGE_IMPORT_BY_NAME*)(start + names->u1.AddressOfData);
            if (std::strcmp(import->Name, name) == 0)
                return (void**)&addresses->u1.Function;
        }
    }
    return nullptr;
}

static void replaceImport(const char* name, void* function) {
    auto address = findImport(name);
    if (!address) {
        log::warn("Couldn't find {}", name);
        return;
    }

    if (auto result = Mod::get()->patch(address, toBytes(function)); !result)
        log::warn("Couldn't replace {}: {}", name, result.unwrapErr());
}

$on_mod(Loaded) {
    if (!Mod::get()->getSettingValue<bool>("fast_loading"))
        return;

    replaceImport("atoi", (void*)&parseInteger);
    replaceImport("atof", (void*)&parseDecimal);
}
