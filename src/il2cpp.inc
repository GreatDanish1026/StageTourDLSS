// ---------------------------------------------------------------------------------------------
// IL2CPP API (exported by GameAssembly.dll)
// ---------------------------------------------------------------------------------------------
struct Il2CppDomain; struct Il2CppAssembly; struct Il2CppImage; struct Il2CppClass;
struct Il2CppType; struct FieldInfo; struct MethodInfo; struct Il2CppObject; struct Il2CppString;
struct Il2CppThread;

#define IL2CPP_API(ret, name, params) using name##_t = ret(*) params; static name##_t name;
IL2CPP_API(Il2CppDomain*, il2cpp_domain_get, ())
IL2CPP_API(const Il2CppAssembly**, il2cpp_domain_get_assemblies, (const Il2CppDomain*, size_t*))
IL2CPP_API(const Il2CppImage*, il2cpp_assembly_get_image, (const Il2CppAssembly*))
IL2CPP_API(const char*, il2cpp_image_get_name, (const Il2CppImage*))
IL2CPP_API(size_t, il2cpp_image_get_class_count, (const Il2CppImage*))
IL2CPP_API(const Il2CppClass*, il2cpp_image_get_class, (const Il2CppImage*, size_t))
IL2CPP_API(Il2CppClass*, il2cpp_class_from_name, (const Il2CppImage*, const char*, const char*))
IL2CPP_API(const char*, il2cpp_class_get_name, (Il2CppClass*))
IL2CPP_API(const char*, il2cpp_class_get_namespace, (Il2CppClass*))
IL2CPP_API(Il2CppClass*, il2cpp_class_get_parent, (Il2CppClass*))
IL2CPP_API(Il2CppClass*, il2cpp_class_get_declaring_type, (Il2CppClass*))
IL2CPP_API(FieldInfo*, il2cpp_class_get_fields, (Il2CppClass*, void**))
IL2CPP_API(const MethodInfo*, il2cpp_class_get_methods, (Il2CppClass*, void**))
IL2CPP_API(FieldInfo*, il2cpp_class_get_field_from_name, (Il2CppClass*, const char*))
IL2CPP_API(const MethodInfo*, il2cpp_class_get_method_from_name, (Il2CppClass*, const char*, int))
IL2CPP_API(const Il2CppType*, il2cpp_class_get_type, (Il2CppClass*))
IL2CPP_API(bool, il2cpp_class_is_enum, (const Il2CppClass*))
IL2CPP_API(bool, il2cpp_class_is_subclass_of, (Il2CppClass*, Il2CppClass*, bool))
IL2CPP_API(Il2CppClass*, il2cpp_class_from_type, (const Il2CppType*))
IL2CPP_API(const char*, il2cpp_field_get_name, (FieldInfo*))
IL2CPP_API(int, il2cpp_field_get_flags, (FieldInfo*))
IL2CPP_API(size_t, il2cpp_field_get_offset, (FieldInfo*))
IL2CPP_API(const Il2CppType*, il2cpp_field_get_type, (FieldInfo*))
IL2CPP_API(void, il2cpp_field_static_get_value, (FieldInfo*, void*))
IL2CPP_API(const char*, il2cpp_method_get_name, (const MethodInfo*))
IL2CPP_API(uint32_t, il2cpp_method_get_param_count, (const MethodInfo*))
IL2CPP_API(const Il2CppType*, il2cpp_method_get_param, (const MethodInfo*, uint32_t))
IL2CPP_API(const Il2CppType*, il2cpp_method_get_return_type, (const MethodInfo*))
IL2CPP_API(uint32_t, il2cpp_method_get_flags, (const MethodInfo*, uint32_t*))
IL2CPP_API(char*, il2cpp_type_get_name, (const Il2CppType*))
IL2CPP_API(int, il2cpp_type_get_type, (const Il2CppType*))
IL2CPP_API(Il2CppObject*, il2cpp_type_get_object, (const Il2CppType*))
IL2CPP_API(void, il2cpp_free, (void*))
IL2CPP_API(Il2CppThread*, il2cpp_thread_attach, (Il2CppDomain*))
IL2CPP_API(Il2CppObject*, il2cpp_runtime_invoke, (const MethodInfo*, void*, void**, Il2CppObject**))
IL2CPP_API(Il2CppClass*, il2cpp_object_get_class, (Il2CppObject*))
IL2CPP_API(void*, il2cpp_object_unbox, (Il2CppObject*))
IL2CPP_API(uint32_t, il2cpp_array_length, (void*))
IL2CPP_API(const uint16_t*, il2cpp_string_chars, (Il2CppString*))
IL2CPP_API(int32_t, il2cpp_string_length, (Il2CppString*))
IL2CPP_API(void, il2cpp_format_exception, (const Il2CppObject*, char*, int))
IL2CPP_API(int, il2cpp_class_array_element_size, (const Il2CppClass*))

static HMODULE g_ga;  // GameAssembly.dll

static bool LoadApi()
{
#define GET(name) if (!(name = (name##_t)GetProcAddress(g_ga, #name))) { Log("Missing export %s", #name); return false; }
    GET(il2cpp_domain_get) GET(il2cpp_domain_get_assemblies) GET(il2cpp_assembly_get_image)
    GET(il2cpp_image_get_name) GET(il2cpp_image_get_class_count) GET(il2cpp_image_get_class)
    GET(il2cpp_class_from_name) GET(il2cpp_class_get_name) GET(il2cpp_class_get_namespace)
    GET(il2cpp_class_get_parent) GET(il2cpp_class_get_declaring_type) GET(il2cpp_class_get_fields)
    GET(il2cpp_class_get_methods) GET(il2cpp_class_get_field_from_name)
    GET(il2cpp_class_get_method_from_name) GET(il2cpp_class_get_type) GET(il2cpp_class_is_enum)
    GET(il2cpp_class_is_subclass_of) GET(il2cpp_class_from_type) GET(il2cpp_field_get_name)
    GET(il2cpp_field_get_flags) GET(il2cpp_field_get_offset) GET(il2cpp_field_get_type)
    GET(il2cpp_field_static_get_value) GET(il2cpp_method_get_name) GET(il2cpp_method_get_param_count)
    GET(il2cpp_method_get_param) GET(il2cpp_method_get_return_type) GET(il2cpp_method_get_flags)
    GET(il2cpp_type_get_name) GET(il2cpp_type_get_type) GET(il2cpp_type_get_object) GET(il2cpp_free)
    GET(il2cpp_thread_attach) GET(il2cpp_runtime_invoke) GET(il2cpp_object_get_class)
    GET(il2cpp_object_unbox) GET(il2cpp_array_length) GET(il2cpp_string_chars)
    GET(il2cpp_string_length) GET(il2cpp_format_exception) GET(il2cpp_class_array_element_size)
#undef GET
    return true;
}

enum : int {
    T_BOOLEAN = 0x02, T_CHAR = 0x03, T_I1 = 0x04, T_U1 = 0x05, T_I2 = 0x06, T_U2 = 0x07, T_I4 = 0x08,
    T_U4 = 0x09, T_I8 = 0x0a, T_U8 = 0x0b, T_R4 = 0x0c, T_R8 = 0x0d, T_STRING = 0x0e,
    T_VALUETYPE = 0x11, T_CLASS = 0x12, T_GENERICINST = 0x15, T_OBJECT = 0x1c, T_SZARRAY = 0x1d
};
static const int FIELD_STATIC = 0x10, FIELD_LITERAL = 0x40;

// Method code pointer: first member of MethodInfo in every IL2CPP version.
static void* Code(const MethodInfo* m) { return m ? *(void* const*)m : nullptr; }
static uintptr_t Rva(void* p) { return p ? (uintptr_t)p - (uintptr_t)g_ga : 0; }
