package CenturionSysVItaniumAbi {
    doc /* System V AMD64, Itanium C++ ABI, section placement, and BMI1 symbol kind constants. */
    private import ScalarValues::*;

    part def SysVArgClassValues {
        doc /* Enumerator ordinals for compiler::SysVArgClass. */
        attribute Integer : Integer = 0;
        attribute SSE : Integer = 1;
        attribute X87 : Integer = 2;
        attribute Memory : Integer = 3;
        attribute NoClass : Integer = 4;
    }

    part def CtorDtorVariantValues {
        doc /* Enumerator ordinals for compiler::CtorDtorVariant. */
        attribute Complete : Integer = 0;
        attribute Base : Integer = 1;
        attribute Deleting : Integer = 2;
    }

    part def SectionKindValues {
        doc /* Enumerator ordinals for compiler::SectionKind. */
        attribute Text : Integer = 0;
        attribute Rodata : Integer = 1;
        attribute Data : Integer = 2;
        attribute Bss : Integer = 3;
        attribute InitArray : Integer = 4;
        attribute TData : Integer = 5;
        attribute TBss : Integer = 6;
    }

    part def ModuleSymbolKindValues {
        doc /* Enumerator values for compiler::ModuleSymbolKind. */
        attribute Function : Integer = 0;
        attribute Struct : Integer = 1;
        attribute Global : Integer = 2;
        attribute Enum : Integer = 3;
        attribute TypeAlias : Integer = 4;
        attribute Template : Integer = 5;
        attribute Namespace : Integer = 6;
    }

    part sysVArgClassValues : SysVArgClassValues;
    part ctorDtorVariantValues : CtorDtorVariantValues;
    part sectionKindValues : SectionKindValues;
    part moduleSymbolKindValues : ModuleSymbolKindValues;
}
