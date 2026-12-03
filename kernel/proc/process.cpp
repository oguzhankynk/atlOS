/**
 * @file process.cpp
 * @author Oguzhan KAYNAK
 * @brief User programs: loading, running in ring 3, system calls, exit.
 */

#include <proc/process.hpp>

#include <stdio.h>
#include <string.h>

#include <core/panic.hpp>
#include <drivers/character_source.hpp>
#include <fs/vfs.hpp>
#include <mm/heap.hpp>
#include <mm/pmm.hpp>
#include <mm/vmm.hpp>
#include <proc/elf.hpp>
#include <sched/scheduler.hpp>
#include <sched/thread.hpp>

extern "C" [[noreturn]] void enterUserMode(uint64_t rip, uint64_t rsp, uint64_t rdi, uint64_t rsi);

namespace Kernel::Process {

using Memory::AddressSpace;

static Runtime* s_runtime {};

void setRuntime(Runtime* runtime)
{
    s_runtime = runtime;
}

Runtime* runtime()
{
    return s_runtime;
}

/// A program file larger than this is refused (it is read into the heap whole)
static constexpr uint64_t maxFileSize = 16ULL * 1024 * 1024;

/// At most this many bytes per read or write call
static constexpr uint64_t maxTransferSize = 4096;

/// Ctrl+C on the keyboard while a program reads it ends the program
static constexpr char controlC = 0x03;

Runtime::Runtime(Memory::PhysicalMemoryManager& pmm, Memory::AddressSpace& kernelSpace, Fs::Vfs& vfs,
    Drivers::CharacterSource& input)
    : m_pmm(pmm)
    , m_kernelSpace(kernelSpace)
    , m_vfs(vfs)
    , m_input(input)
{
    // Process 0: the kernel. Its threads are the kernel threads; it has no
    // records of them, the scheduler does
    m_kernelProcess.pid = 0;
    strncpy(m_kernelProcess.name, "kernel", sizeof(m_kernelProcess.name) - 1);
    m_kernelProcess.space = &kernelSpace;
}

// ------------------------------------------------------------
// Loading
// ------------------------------------------------------------

bool Runtime::load(const char* path, Process& process, uint64_t heapSize)
{
    Fs::FileInfo info;
    if (!m_vfs.stat(path, info) || info.isDirectory) {
        printf("%s: no such file\n", path);
        return false;
    }
    if (info.size > maxFileSize) {
        printf("%s: larger than %lu MB\n", path, maxFileSize >> 20);
        return false;
    }

    auto* file = static_cast<uint8_t*>(kmalloc(info.size ? info.size : 1));
    if (!file || m_vfs.read(path, 0, file, info.size) != (int64_t)info.size) {
        printf("%s: can not read\n", path);
        kfree(file);
        return false;
    }

    ElfImage image;
    ElfError error = parseElf(file, info.size, image);
    if (error != ElfError::None) {
        printf("%s: %s\n", path, elfErrorName(error));
        kfree(file);
        return false;
    }

    // Each segment: its 2 MB pages (zeroed), then its bytes from the file. The
    // address space is not active: the bytes go in through the physmap
    AddressSpace& space = *process.space;
    uint64_t imageEnd = 0; // behind the last segment's last page
    for (uint32_t i = 0; i < image.segmentCount; i++) {
        const ElfSegment& segment = image.segments[i];
        uint64_t first = segment.virtAddr & ~(uint64_t)(Memory::pageSize2Mb - 1);
        uint64_t last = (segment.virtAddr + segment.memSize - 1) & ~(uint64_t)(Memory::pageSize2Mb - 1);
        if (last + Memory::pageSize2Mb > imageEnd)
            imageEnd = last + Memory::pageSize2Mb;
        uint64_t flags = AddressSpace::User | (segment.writable ? (uint64_t)AddressSpace::Writable : 0);
        if (!space.allocateAt(first, (last - first) / Memory::pageSize2Mb + 1, flags)) {
            printf("%s: out of memory\n", path);
            kfree(file);
            return false;
        }

        for (uint64_t done = 0; done < segment.fileSize;) {
            uint64_t virt = segment.virtAddr + done;
            uint64_t inPage = Memory::pageSize2Mb - (virt & (Memory::pageSize2Mb - 1));
            uint64_t chunk = segment.fileSize - done < inPage ? segment.fileSize - done : inPage;
            uint64_t phys;
            space.translate((const void*)virt, phys);
            memcpy(Memory::physToVirt(phys), file + segment.fileOffset + done, chunk);
            done += chunk;
        }
    }
    kfree(file);

    // The stack: one writable page at the top of the user range
    uint64_t stackPage = stackTop & ~(uint64_t)(Memory::pageSize2Mb - 1);
    if (!space.allocateAt(stackPage, 1, AddressSpace::User | AddressSpace::Writable)) {
        printf("%s: out of memory for the stack\n", path);
        return false;
    }

    // The heap: zeroed, writable pages right behind the image. The program's
    // malloc divides them up; the kernel only says where they are (auxv)
    uint64_t heapPages = (heapSize + Memory::pageSize2Mb - 1) / Memory::pageSize2Mb;
    process.heapBase = imageEnd;
    process.heapSize = heapPages * Memory::pageSize2Mb;
    if (heapPages && !space.allocateAt(process.heapBase, heapPages, AddressSpace::User | AddressSpace::Writable)) {
        printf("%s: out of memory for a %lu MB heap\n", path, process.heapSize >> 20);
        return false;
    }

    process.entry = image.entry;
    return true;
}

// The stack at the start, as the System V ABI has it (higher addresses on top):
//
//   stackTop  ->  the strings "prog\0" "arg\0" ...
//                 (padding: rsp must be 16 byte aligned)
//                 auxv: (AT_PAGESZ, 2 MB) (heap base) (heap size) (AT_NULL, 0)
//                 envp: NULL (no environment)
//                 argv[argc]: NULL
//                 argv[0] .. argv[argc - 1]: pointers to the strings
//   rsp       ->  argc
bool Runtime::pushArguments(Process& process, int argc, const char* const* argv)
{
    if (argc < 1 || argc > maxArguments) {
        printf("%s: 1 to %d arguments\n", process.name, maxArguments);
        return false;
    }
    uint64_t stringBytes = 0;
    for (int i = 0; i < argc; i++)
        stringBytes += strlen(argv[i]) + 1;
    if (stringBytes > maxArgumentBytes) {
        printf("%s: the arguments are longer than %lu bytes\n", process.name, maxArgumentBytes);
        return false;
    }

    // The stack page is not active: write it through the physmap
    uint64_t stackPage = stackTop & ~(uint64_t)(Memory::pageSize2Mb - 1);
    uint64_t physical;
    process.space->translate((const void*)stackPage, physical);
    auto* page = static_cast<uint8_t*>(Memory::physToVirt(physical));
    auto at = [&](uint64_t address) { return page + (address - stackPage); };

    constexpr uint64_t auxvEntries = 4;
    uint64_t words = 1 + (uint64_t)argc + 1 + 1 + 2 * auxvEntries; // argc, argv[], NULL, envp NULL, auxv
    uint64_t strings = stackTop - stringBytes;
    uint64_t rsp = (strings - words * 8) & ~(uint64_t)15;

    auto* stack = reinterpret_cast<uint64_t*>(at(rsp));
    stack[0] = (uint64_t)argc;
    uint64_t next = strings;
    for (int i = 0; i < argc; i++) {
        uint64_t length = strlen(argv[i]) + 1;
        memcpy(at(next), argv[i], length);
        stack[1 + i] = next; // the address the program sees
        next += length;
    }
    stack[1 + argc] = 0; // argv[argc]
    stack[2 + argc] = 0; // envp[0]

    const uint64_t auxv[2 * auxvEntries] = {
        Abi::AuxPageSize,
        Memory::pageSize2Mb, //
        Abi::AuxHeapBase,
        process.heapBase, //
        Abi::AuxHeapSize,
        process.heapSize, //
        Abi::AuxNull,
        0,
    };
    for (uint64_t i = 0; i < 2 * auxvEntries; i++)
        stack[3 + argc + i] = auxv[i];

    process.stackPointer = rsp;
    return true;
}

Abi::ProcessId Runtime::freePid() const
{
    // The lowest number no living (or not yet freed) program has; 0 is the kernel
    for (Abi::ProcessId pid = 1;; pid++) {
        if (!find(pid))
            return pid;
    }
}

int Runtime::spawn(const char* path, int argc, const char* const* argv, uint64_t heapSize)
{
    reap();
    if (heapSize > maxHeapSize) {
        printf("%s: the heap can be at most %lu MB\n", path, maxHeapSize >> 20);
        return -1;
    }
    if (m_count == maxProcesses) {
        printf("%s: already %u programs running\n", path, maxProcesses);
        return -1;
    }

    auto* process = new Process {};
    process->pid = freePid();
    process->runtime = this;
    // The name is the last path component
    const char* name = path;
    for (const char* c = path; *c; c++) {
        if (*c == '/')
            name = c + 1;
    }
    strncpy(process->name, name, sizeof(process->name) - 1);
    process->space = new AddressSpace(m_pmm, m_kernelSpace);

    if (!load(path, *process, heapSize) || !pushArguments(*process, argc, argv)) {
        delete process->space;
        delete process;
        return -1;
    }

    // The main thread: number 0, the stack load mapped, started at the ELF entry
    process->stackPages = 1;
    process->mainThread = createThread(*process, 0, process->entry, process->stackPointer, 0, 0);

    m_processes[m_count++] = process;
    return (int)process->pid;
}

// A kernel thread whose first act is to drop to ring 3. It runs on the
// program's tables (cr3) and shows the program's name in "tasks"
UserThread* Runtime::createThread(Process& process, uint32_t stackSlot, uint64_t entry, uint64_t stackPointer,
    uint64_t argument0, uint64_t argument1)
{
    auto* thread = new UserThread {};
    thread->process = &process;
    thread->number = process.nextThreadNumber++;
    thread->stackSlot = stackSlot;
    thread->entry = entry;
    thread->stackPointer = stackPointer;
    thread->arguments[0] = argument0;
    thread->arguments[1] = argument1;

    Threading::Scheduler& scheduler = Threading::currentScheduler();
    thread->thread = new Threading::Thread(scheduler, m_kernelSpace, threadEntry, thread, false);
    Threading::TCB& tcb = thread->thread->getTCB();
    tcb.regs.cr3 = process.space->pml4Physical();
    tcb.owner = &process;
    tcb.name = process.name;
    tcb.id = Abi::makeThreadId(process.pid, thread->number);

    process.threads.pushBack(*thread);
    process.threadCount++;
    scheduler.addTask(*thread->thread);
    return thread;
}

int64_t Runtime::threadEntry(void* userThread)
{
    auto* thread = static_cast<UserThread*>(userThread);

    // Started after the process began to die: it never reaches ring 3
    if (thread->process->dying)
        thread->process->runtime->endCurrentThread(*thread->process, thread->process->exitCode);

    enterUserMode(thread->entry, thread->stackPointer, thread->arguments[0], thread->arguments[1]);
}

// The record of an ended thread: its kernel thread (TCB, kernel stack) and
// its user stack page go back. Not for the main thread: its stack goes with
// the address space
void Runtime::freeThread(Process& process, UserThread& thread)
{
    process.threads.remove(thread);
    delete thread.thread;
    if (thread.stackSlot != 0) {
        process.space->freeAt(mainStackPage - thread.stackSlot * stackSlotSize, 1);
        process.stackPages--;
    }
    delete &thread;
}

void Runtime::reap()
{
    // A program's threads can not free their own stacks: the next caller does
    for (uint32_t i = 0; i < m_count;) {
        Process* process = m_processes[i];
        bool allEnded = process->exited;
        for (UserThread* t = process->threads.first(); t && allEnded; t = process->threads.next(*t))
            allEnded = t->thread->getTCB().state == Threading::ThreadState::Terminated;
        if (!allEnded) {
            i++;
            continue;
        }
        while (UserThread* thread = process->threads.popFront()) {
            delete thread->thread;
            delete thread;
        }
        delete process->space;
        delete process;
        m_processes[i] = m_processes[--m_count];
        m_processes[m_count] = nullptr;
    }
}

int64_t Runtime::wait(uint32_t pid)
{
    Process* process = nullptr;
    for (uint32_t i = 0; i < m_count; i++) {
        if (m_processes[i]->pid == pid)
            process = m_processes[i];
    }
    if (!process)
        return -1;

    // The last thread gives it, then ends: by the time this one runs again
    // every thread of the program has left the queue and can be freed
    process->done.take();
    int64_t code = process->exitCode;
    reap();
    return code;
}

Process* Runtime::current()
{
    return static_cast<Process*>(Threading::currentTask().owner);
}

UserThread* Runtime::currentThread(Process& process)
{
    Threading::TCB& self = Threading::currentTask();
    for (UserThread* thread = process.threads.first(); thread; thread = process.threads.next(*thread)) {
        if (&thread->thread->getTCB() == &self)
            return thread;
    }
    kernelPanic("Process: the running thread is not one of its process");
}

const Process* Runtime::find(Abi::ProcessId pid) const
{
    if (pid == 0)
        return &m_kernelProcess;
    for (uint32_t i = 0; i < m_count; i++) {
        if (m_processes[i]->pid == pid)
            return m_processes[i];
    }
    return nullptr;
}

const UserThread* Runtime::stackOverflowAt(const Process& process, uint64_t address) const
{
    for (const UserThread* thread = process.threads.first(); thread; thread = process.threads.next(*thread)) {
        // The guard: the unmapped 2 MB just below the thread's stack page; a
        // stack grows down, so that is where one that runs over lands
        uint64_t guard = mainStackPage - thread->stackSlot * stackSlotSize - Memory::pageSize2Mb;
        if (address >= guard && address < guard + Memory::pageSize2Mb)
            return thread;
    }
    return nullptr;
}

// ------------------------------------------------------------
// Threads
// ------------------------------------------------------------

int64_t Runtime::startThread(Process& process, uint64_t trampoline, uint64_t entry, uint64_t arg)
{
    // The program's own code: anything else would fault in ring 3 anyway
    if (trampoline < Memory::userBase || trampoline >= Memory::userEnd)
        return Abi::ErrorFault;

    // Two 2 MB blocks: the user stack and the kernel stack (the kernel heap
    // may need one more for the records). The kernel stack's allocation
    // would panic when out of memory, so the check comes first
    if (m_pmm.freeBlockCount() < 3)
        return Abi::ErrorNoMemory;

    // The lowest stack slot no thread record holds
    uint32_t slot = 1;
    for (bool taken = true; taken; slot += taken) {
        taken = false;
        for (UserThread* t = process.threads.first(); t && !taken; t = process.threads.next(*t))
            taken = t->stackSlot == slot;
    }
    uint64_t stackPage = mainStackPage - slot * stackSlotSize;
    if (!process.space->allocateAt(stackPage, 1, AddressSpace::User | AddressSpace::Writable))
        return Abi::ErrorNoMemory;
    process.stackPages++;

    // It starts in trampoline(entry, arg) as if called: rsp + 8 is 16 byte
    // aligned, the return address at rsp is 0 (the page is zeroed). The
    // trampoline never returns: it passes what entry returns to exitThread
    uint64_t rsp = stackPage + Memory::pageSize2Mb - 8;
    UserThread* thread = createThread(process, slot, trampoline, rsp, entry, arg);
    return (int64_t)thread->thread->id();
}

int64_t Runtime::waitThread(Process& process, Abi::ThreadId tid)
{
    UserThread* self = currentThread(process);
    UserThread* target = nullptr;
    if (Abi::processOf(tid) == process.pid) {
        for (UserThread* t = process.threads.first(); t; t = process.threads.next(*t)) {
            if (t->number == Abi::numberOf(tid))
                target = t;
        }
    }
    if (!target)
        return Abi::ErrorNoProcess;
    if (target == self)
        return Abi::ErrorDeadlock;
    // The main thread's end is the process's end; a second waiter would find the record gone
    if (target == process.mainThread || target->waitedFor)
        return Abi::ErrorInvalid;

    target->waitedFor = true;
    int64_t code = target->thread->wait();

    // Woken because the process is dying: end here, the record goes with the process
    if (process.dying)
        endCurrentThread(process, process.exitCode);

    freeThread(process, *target);
    return code;
}

// The process ends: every thread ends when it next returns to ring 3 or
// starts. A sleeping thread is woken at once to end; a thread waiting for
// the keyboard ends at the next key, one waiting for another thread when
// that one ends (there is no cancellable wait yet, see README.md)
void Runtime::startDying(Process& process, int64_t code)
{
    if (process.dying)
        return;
    process.dying = true;
    process.exitCode = code;
    for (UserThread* t = process.threads.first(); t; t = process.threads.next(*t)) {
        Threading::TCB& tcb = t->thread->getTCB();
        if (tcb.state == Threading::ThreadState::Sleeping)
            tcb.wakeTick = 0;
    }
}

void Runtime::endCurrentThread(Process& process, int64_t code)
{
    UserThread* self = currentThread(process);

    // The main thread's end is the process's end
    if (self == process.mainThread)
        startDying(process, code);

    process.threadCount--;
    if (process.threadCount == 0) {
        process.exited = true;
        printf("[pid %u %s exited with %ld]\n", process.pid, process.name, process.exitCode);
        process.done.give();
    }

    // Back to the kernel's tables: the program's may be freed before this
    // thread is switched away from for the last time
    m_kernelSpace.activate();
    self->thread->getTCB().regs.cr3 = m_kernelSpace.pml4Physical();
    Threading::exitThread(code);
}

// ------------------------------------------------------------
// System calls and exit
// ------------------------------------------------------------

// The program's path, copied out of its memory byte by byte: every byte must
// be on its user pages, the string must end within maxPath
static int64_t copyPath(Process& process, uint64_t address, char* path)
{
    for (uint32_t i = 0; i < OpenFile::maxPath; i++) {
        if (!process.space->isUserAccessible(address + i, 1, false))
            return Abi::ErrorFault;
        path[i] = reinterpret_cast<const char*>(address)[i];
        if (path[i] == '\0')
            return 0;
    }
    return Abi::ErrorNameTooLong;
}

OpenFile* Runtime::openFile(Process& process, uint64_t fd)
{
    if (fd < (uint64_t)Process::firstFileDescriptor || fd >= Process::firstFileDescriptor + Process::maxOpenFiles)
        return nullptr;
    OpenFile& file = process.files[fd - Process::firstFileDescriptor];
    return file.used ? &file : nullptr;
}

int64_t Runtime::write(Process& process, uint64_t fd, uint64_t buffer, uint64_t size)
{
    if (size > maxTransferSize)
        return Abi::ErrorInvalid;

    // The program may hand any address: only its own user pages are read
    if (!process.space->isUserAccessible(buffer, size, false))
        return Abi::ErrorFault;

    // 1 (standard output) and 2 (standard error): the screen
    if (fd == 1 || fd == 2) {
        printf("%.*s", (int)size, reinterpret_cast<const char*>(buffer));
        return (int64_t)size;
    }

    OpenFile* file = openFile(process, fd);
    if (!file || !file->writable)
        return Abi::ErrorBadFile;
    if (file->append) {
        Fs::FileInfo info;
        file->offset = m_vfs.stat(file->path, info) ? info.size : 0;
    }
    int64_t written = m_vfs.write(file->path, file->offset, reinterpret_cast<const void*>(buffer), size);
    if (written < 0)
        return Abi::ErrorIo;
    file->offset += (uint64_t)written;
    return written;
}

int64_t Runtime::readConsole(char* buffer, uint64_t size)
{
    // Wait for the first key, then take the ones already there. Raw: no
    // echo, no line editing; Enter arrives as '\n' (a terminal sends '\r')
    char c = m_input.read();
    uint64_t count = 0;
    do {
        if (c == controlC) {
            printf("^C\n");
            exitProcess(128 + 2); // like a shell's 128 + SIGINT
        }
        buffer[count++] = c == '\r' ? '\n' : c;
    } while (count < size && m_input.tryRead(c));
    return (int64_t)count;
}

int64_t Runtime::read(Process& process, uint64_t fd, uint64_t buffer, uint64_t size)
{
    if (size > maxTransferSize)
        return Abi::ErrorInvalid;
    if (!process.space->isUserAccessible(buffer, size, true))
        return Abi::ErrorFault;
    if (size == 0)
        return 0;

    // 0 (standard input): the keyboard and the serial terminal
    if (fd == 0)
        return readConsole(reinterpret_cast<char*>(buffer), size);

    OpenFile* file = openFile(process, fd);
    if (!file || !file->readable)
        return Abi::ErrorBadFile;
    int64_t count = m_vfs.read(file->path, file->offset, reinterpret_cast<void*>(buffer), size);
    if (count < 0)
        return Abi::ErrorIo;
    file->offset += (uint64_t)count;
    return count;
}

int64_t Runtime::open(Process& process, uint64_t pathAddress, uint64_t flags)
{
    uint64_t mode = flags & Abi::OpenAccessMode;
    if (mode == Abi::OpenAccessMode)
        return Abi::ErrorInvalid;

    char path[OpenFile::maxPath];
    int64_t copied = copyPath(process, pathAddress, path);
    if (copied < 0)
        return copied;
    // A program has no current directory: paths start at the root
    if (path[0] != '/')
        return Abi::ErrorNoEntry;

    OpenFile* file = nullptr;
    for (OpenFile& slot : process.files) {
        if (!slot.used) {
            file = &slot;
            break;
        }
    }
    if (!file)
        return Abi::ErrorTooManyFiles;

    bool writable = mode != Abi::OpenReadOnly;
    Fs::FileInfo info;
    bool exists = m_vfs.stat(path, info);
    if (exists && info.isDirectory)
        return Abi::ErrorIsDirectory;
    if (!exists && !(flags & Abi::OpenCreate))
        return Abi::ErrorNoEntry;

    // There is no truncate: an emptied file is removed and created again
    if (exists && writable && (flags & Abi::OpenTruncate) && !m_vfs.remove(path))
        return Abi::ErrorIo;
    if ((!exists || (writable && (flags & Abi::OpenTruncate))) && !m_vfs.create(path))
        return Abi::ErrorNoEntry; // most likely the directory does not exist

    *file = OpenFile {};
    file->used = true;
    process.openFileCount++;
    file->readable = mode != Abi::OpenWriteOnly;
    file->writable = writable;
    file->append = writable && (flags & Abi::OpenAppend);
    strncpy(file->path, path, sizeof(file->path) - 1);
    return Process::firstFileDescriptor + (file - process.files);
}

int64_t Runtime::close(Process& process, uint64_t fd)
{
    OpenFile* file = openFile(process, fd);
    if (!file)
        return Abi::ErrorBadFile;
    file->used = false;
    process.openFileCount--;
    return 0;
}

void Runtime::systemCall(InterruptFrame& frame)
{
    Process* process = current();
    if (!process)
        kernelPanic("int 0x80 from a kernel thread");

    switch (frame.rax) {
    case Abi::SysExitProcess:
        exitProcess((int64_t)frame.rdi);
    case Abi::SysWrite:
        frame.rax = (uint64_t)write(*process, frame.rdi, frame.rsi, frame.rdx);
        break;
    case Abi::SysRead:
        frame.rax = (uint64_t)read(*process, frame.rdi, frame.rsi, frame.rdx);
        break;
    case Abi::SysOpen:
        frame.rax = (uint64_t)open(*process, frame.rdi, frame.rsi);
        break;
    case Abi::SysClose:
        frame.rax = (uint64_t)close(*process, frame.rdi);
        break;
    case Abi::SysYield:
        Threading::yield();
        frame.rax = 0;
        break;
    case Abi::SysSleep:
        Threading::sleep(frame.rdi);
        frame.rax = 0;
        break;
    case Abi::SysCurrentProcess:
        frame.rax = process->pid;
        break;
    case Abi::SysUptime:
        frame.rax = Threading::currentScheduler().ticks();
        break;
    case Abi::SysStartThread:
        frame.rax = (uint64_t)startThread(*process, frame.rdi, frame.rsi, frame.rdx);
        break;
    case Abi::SysExitThread:
        endCurrentThread(*process, (int64_t)frame.rdi);
    case Abi::SysWaitThread:
        frame.rax = (uint64_t)waitThread(*process, frame.rdi);
        break;
    case Abi::SysCurrentThread:
        frame.rax = Threading::currentThread();
        break;
    default:
        frame.rax = (uint64_t)Abi::ErrorNoSystemCall;
        break;
    }

    // Back to ring 3 only while the process lives: a call that waited may
    // return after another thread ended the process
    if (process->dying)
        endCurrentThread(*process, process->exitCode);
}

void Runtime::exitProcess(int64_t code)
{
    Process* process = current();
    if (!process)
        kernelPanic("exitProcess from a kernel thread");

    startDying(*process, code);
    endCurrentThread(*process, code);
}

} // namespace Kernel::Process
