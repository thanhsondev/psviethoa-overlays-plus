#pragma once

#include "monodef.h"
#include "psvh_ui.hpp"
#include <cstdint>
#include <cstddef>
#include <string>
#include <type_traits>

typedef int (*sceKernelDlsym_t)(int handle, const char* sym, void** addrp);

extern "C" {
    extern uintptr_t ptr_syscall;
    extern sceKernelDlsym_t p_sceKernelDlsym;
    long __syscall(long sysno, ...);
}

// Global mono pointers
extern MonoDomain* Root_Domain;
extern MonoImage* pui_img;
extern MonoImage* AppSystem_img;
extern MonoImage* Core_img;
extern MonoObject* Game;
extern uintptr_t g_libmono_mapbase;

// Function pointers to mono runtime
extern MonoDomain* (*mono_get_root_domain)(void);
extern MonoDomain* (*mono_domain_get)(void);
extern MonoAssembly* (*mono_domain_assembly_open)(MonoDomain*, const char*);
extern MonoImage* (*mono_assembly_get_image)(MonoAssembly*);
extern MonoClass* (*mono_class_from_name)(MonoImage*, const char*, const char*);
extern MonoMethod* (*mono_class_get_method_from_name)(MonoClass*, const char*, int);
extern MonoProperty* (*mono_class_get_property_from_name)(MonoClass*, const char*);
extern MonoMethod* (*mono_property_get_get_method)(MonoProperty*);
extern MonoMethod* (*mono_property_get_set_method)(MonoProperty*);
extern void* (*mono_compile_method)(MonoMethod*);
extern MonoObject* (*mono_runtime_invoke)(MonoMethod*, void*, void**, MonoObject**);
extern void (*mono_runtime_object_init)(MonoObject*);
extern MonoObject* (*mono_object_new)(MonoDomain*, MonoClass*);
extern void* (*mono_object_unbox)(MonoObject*);
extern MonoString* (*mono_string_new)(MonoDomain*, const char*);
extern char* (*mono_string_to_utf8)(MonoString*);
extern void* (*mono_thread_attach)(MonoDomain*);
extern void* (*mono_thread_current)(void);
extern void (*mono_thread_detach)(void*);

int get_module_handle(pid_t pid, const char* module_name, uintptr_t* out_mapbase = nullptr);
void* resolve_symbol(int handle, uintptr_t mapbase, const char* name);
bool resolve_mono_symbols(int libmono_handle, uintptr_t mapbase);
MonoImage* getDLLimage(const char* dll_name);
MonoObject* New_Object(MonoClass* klass);
MonoObject* CreateUIColor(float r, float g, float b, float a);
MonoObject* CreateUIFont(int size, int style, int weight);
void Widget_Append_Child(MonoObject* widget, MonoObject* child);

enum SetResult { SET_DONE, SET_FAILED, SET_NEEDS_THUNK };
/* A managed exception must not leave native code: it would end SceShellUI. */
SetResult Invoke_Setter(MonoMethod* setter, MonoObject* instance, const char* name, void* argument);
MonoMethod* Find_Setter(MonoClass* klass, const char* property_name);

/* Widgets may only change on the UI thread. A call from elsewhere is moved there. */
template <typename Param>
void Set_Property(MonoClass* Klass, MonoObject* Instance, const char* Property_Name, Param Value) {
    if (!Klass || !Instance) return;
    if (!g_psvh_ui.running()) {
        psvh_ui([&] { Set_Property(Klass, Instance, Property_Name, Value); });
        return;
    }
    MonoMethod* Set_Method = Find_Setter(Klass, Property_Name);
    if (!Set_Method) return;
    void* argument;
    if constexpr (std::is_pointer_v<Param>) argument = (void*)Value;
    else argument = &Value;
    if (Invoke_Setter(Set_Method, Instance, Property_Name, argument) != SET_NEEDS_THUNK) return;
    uint64_t thunk = (uint64_t)mono_compile_method(Set_Method);
    if (!thunk) return;
    void(*Method)(MonoObject*, Param) = (void(*)(MonoObject*, Param))thunk;
    Method(Instance, Value);
}

/* For structs (UIColor, UIFont): Value points at the unboxed data. */
template <typename Param>
void Set_Property_Invoke(MonoClass* Klass, MonoObject* Instance, const char* Property_Name, Param Value) {
    if (!Klass || !Instance) return;
    if (!g_psvh_ui.running()) {
        psvh_ui([&] { Set_Property_Invoke(Klass, Instance, Property_Name, Value); });
        return;
    }
    if (MonoMethod* Set_Method = Find_Setter(Klass, Property_Name))
        Invoke_Setter(Set_Method, Instance, Property_Name, (void*)Value);
}

template <typename... Args>
void Invoke_Ctor(MonoClass* klass, MonoObject* instance, Args... args) {
    int count = sizeof...(args);
    MonoMethod* method = mono_class_get_method_from_name(klass, ".ctor", count);
    if (!method) return;
    uint64_t thunk = (uint64_t)mono_compile_method(method);
    if (!thunk) return;
    void(*fn)(MonoObject*, Args...) = (void(*)(MonoObject*, Args...))thunk;
    fn(instance, args...);
}
