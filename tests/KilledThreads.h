#pragma once

#include <iostream>

#if defined(_WIN32) && defined(_M_X64)
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#undef near     // macros de Windows de 16 bits: chocan con HitListener::near
#undef far
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

/** Vigila que nadie mate un hilo a la fuerza (TerminateThread) mientras vive. Un hilo muerto asi se lleva
    los cerrojos que tuviera cogidos: si es el de carga de DLL de Windows, el programa entero (el DAW) se
    queda colgado en cuanto algo cree o cierre otro hilo.

    Todas las muertes de hilos pasan por NtTerminateThread. Se cambia su principio por un salto a nuestra
    version, que apunta las que pide otro hilo (y las de quien se va con el cerrojo cogido) y luego llama a
    la original, copiada aparte. Solo para pruebas. */
class KilledThreads
{
public:
    struct Kill
    {
        std::string callers;    // modulos y desplazamientos de quien la pide
        DWORD thread = 0;
    };

    KilledThreads()
    {
        auto* target = (unsigned char*) GetProcAddress (GetModuleHandleW (L"ntdll.dll"), "NtTerminateThread");
        auto* copy = (unsigned char*) VirtualAlloc (nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        // Forma conocida de una llamada al sistema en x64: mov r10,rcx; mov eax,numero; ... syscall; ret (24 bytes, sin saltos relativos fuera)
        if (target == nullptr || copy == nullptr || target[0] != 0x4C || target[1] != 0x8B || target[2] != 0xD1 || target[3] != 0xB8)
            return;
        std::memcpy (copy, target, 24);
        original() = (NtTerminate) (void*) copy;

        unsigned char jump[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };   // mov rax, direccion; jmp rax
        const auto address = (unsigned long long) &replacement;
        std::memcpy (jump + 2, &address, 8);

        DWORD before = 0;
        if (! VirtualProtect (target, sizeof (jump), PAGE_EXECUTE_READWRITE, &before))
            return;
        std::memcpy (target, jump, sizeof (jump));
        VirtualProtect (target, sizeof (jump), before, &before);
        FlushInstructionCache (GetCurrentProcess(), target, sizeof (jump));

        // Se prueba a si mismo: un hilo que no hace nada, matado a proposito, tiene que quedar apuntado
        const auto victim = CreateThread (nullptr, 0, [] (void*) -> DWORD { Sleep (INFINITE); return 0; }, nullptr, 0, nullptr);
        Sleep (50);
        quiet() = true;
        TerminateThread (victim, 0);
        WaitForSingleObject (victim, 1000);
        CloseHandle (victim);
        quiet() = false;
        const std::lock_guard<std::mutex> lock (mutex());
        watching() = kills().size() == 1;
        kills().clear();
    }

    /** Hilos muertos a la fuerza hasta ahora, los haya matado quien los haya matado. */
    static int count()
    {
        const std::lock_guard<std::mutex> lock (mutex());
        return (int) kills().size();
    }

    /** El vigilante funciona (se ha probado al empezar). */
    static bool& watching()                  { static bool on = false; return on; }

private:
    using NtTerminate = LONG (NTAPI*) (HANDLE, LONG);

    static NtTerminate& original()           { static NtTerminate f = nullptr; return f; }
    static std::vector<Kill>& kills()        { static std::vector<Kill> list; return list; }
    static std::mutex& mutex()               { static std::mutex m; return m; }
    static std::atomic<bool>& quiet()        { static std::atomic<bool> q { false }; return q; }

    /** El hilo que tiene cogido el cerrojo de carga de DLL (PEB->LoaderLock->OwningThread). */
    static DWORD loaderLockOwner()
    {
        const auto peb = (const char*) __readgsqword (0x60);
        const auto section = *(const CRITICAL_SECTION* const*) (peb + 0x110);
        return (DWORD) (ULONG_PTR) section->OwningThread;
    }

    static std::string where (void* address)
    {
        HMODULE module = nullptr;
        GetModuleHandleExW (GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR) address, &module);
        char path[MAX_PATH] {}, offset[32] {};
        GetModuleFileNameA (module, path, MAX_PATH);
        const char* name = std::strrchr (path, '\\');
        sprintf_s (offset, "+%llx", (unsigned long long) ((char*) address - (char*) module));
        return std::string (name != nullptr ? name + 1 : path) + offset;
    }

    static LONG NTAPI replacement (HANDLE thread, LONG status)
    {
        const auto self = GetCurrentThreadId();
        const auto id = thread == nullptr || thread == GetCurrentThread() ? self : GetThreadId (thread);
        const bool holding = loaderLockOwner() == id;

        // Uno que se va el solo y sin el cerrojo es lo normal
        if (id != self || holding)
        {
            void* frames[8] {};
            const int n = CaptureStackBackTrace (1, 8, frames, nullptr);
            Kill k;
            k.thread = id;
            for (int i = 0; i < n; ++i)
                k.callers += (i > 0 ? " < " : "") + where (frames[i]);
            if (! quiet())
                std::cout << "  !! hilo " << id << (id == self ? " se va" : " matado a la fuerza")
                          << (holding ? " CON EL CERROJO DE CARGA COGIDO" : "") << ": " << k.callers << std::endl;
            const std::lock_guard<std::mutex> lock (mutex());
            kills().push_back (k);
        }
        return original() (thread, status);
    }
};

/** Hace que los hilos nuevos tarden en arrancar, como con el ordenador ahogado: Windows llama a esto al
    empezar cada hilo, con el cerrojo de carga de DLL cogido. Es el momento en que matar un hilo deja
    colgado el programa entero. */
struct SlowThreadStart
{
    explicit SlowThreadStart (int ms)   { delay() = ms; }
    ~SlowThreadStart()                  { delay() = 0; }

    static std::atomic<int>& delay()    { static std::atomic<int> d { 0 }; return d; }

    static void NTAPI onThread (void*, DWORD reason, void*)
    {
        if (reason == DLL_THREAD_ATTACH && delay() > 0)
            Sleep ((DWORD) delay().load());
    }
};

#pragma comment (linker, "/INCLUDE:_tls_used")
#pragma comment (linker, "/INCLUDE:beatshufflerSlowThreadStart")
#pragma const_seg (".CRT$XLF")
extern "C" extern const PIMAGE_TLS_CALLBACK beatshufflerSlowThreadStart;
extern "C" const PIMAGE_TLS_CALLBACK beatshufflerSlowThreadStart = &SlowThreadStart::onThread;
#pragma const_seg()

#else

/** Fuera de Windows de 64 bits no se vigila. */
struct KilledThreads
{
    static int count() { return 0; }
    static bool watching() { return true; }
};

struct SlowThreadStart
{
    explicit SlowThreadStart (int) {}
};

#endif
