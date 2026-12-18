#include "runtime.hpp"

#include "planner.hpp"
#include "pool_io.hpp"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace vise_textures {

namespace {

// ---- GTA VI 1.0.2.1 DirectStorage layout --------------------------------------------------------
constexpr DWORD kExpectedImageSize = 0x0B06D000u;    // 184,995,840 bytes
constexpr DWORD kExpectedTimestamp = 0x6AF783D4u;    // COFF TimeDateStamp
constexpr std::uintptr_t kGetFactoryIatRva = 0x6793FB8;  // game import slot for DStorageGetFactory
constexpr GUID kFactoryIid = {0x62959D11, 0xD45F, 0x4884, {0xA0, 0xA3, 0xF7, 0x86, 0x2E, 0xA2, 0x43, 0xAE}};
constexpr int kOpenFileSlot = 4;
constexpr int kCreateQueueSlot = 10;
constexpr int kEnqueueSlot = 3;
constexpr std::uint64_t kZlibFlag = 1;
constexpr std::uint64_t kMemorySourceFlag = 1ull << 22;
constexpr const wchar_t* kGameFolderFallback = L"C:\\Games\\Grand Theft Auto VI\\game";

// ---- log queue (drained on the VISE tick thread) -----------------------------------------------
std::mutex g_log_mx;
std::deque<std::string> g_log_lines;
constexpr std::size_t kMaxQueuedLogs = 4096;

ULONGLONG g_t0 = 0;

double secs() { return static_cast<double>(GetTickCount64() - g_t0) / 1000.0; }

std::string format(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

void log_line(std::string line) {
    std::lock_guard<std::mutex> lock(g_log_mx);
    if (g_log_lines.size() < kMaxQueuedLogs) {
        g_log_lines.push_back(std::move(line));
    }
}

std::string narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (const wchar_t c : w) {
        s.push_back(c < 128 ? static_cast<char>(c) : '?');
    }
    return s;
}

std::wstring widen_ascii(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (const char c : s) {
        w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    }
    return w;
}

// ---- pool state -----------------------------------------------------------------------------------
struct PoolState {
    PoolPlan plan;
    std::atomic<const void*> file_object{nullptr};
    std::atomic<bool> swapped{false};
    std::atomic<ULONGLONG> keys_served{0};
    std::atomic<int> reads{0};
};

std::vector<std::unique_ptr<PoolState>> g_pools;
std::uintptr_t g_game = 0;
std::atomic<bool> g_stop{false};
std::thread g_thread;

bool readable_ptr(const void* p, std::size_t n, bool exec) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (p == nullptr || VirtualQuery(p, &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT ||
        (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) {
        return false;
    }
    if (exec && (mbi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) == 0u) {
        return false;
    }
    const auto* begin = static_cast<const std::uint8_t*>(p);
    const auto* region = static_cast<const std::uint8_t*>(mbi.BaseAddress);
    return begin + n <= region + mbi.RegionSize;
}

bool safe_copy(void* dst, const void* src, std::size_t n) {
    __try {
        std::memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint64_t word_at(const void* p) {
    std::uint64_t v = 0;
    safe_copy(&v, p, sizeof(v));
    return v;
}

// ---- DirectStorage hooks --------------------------------------------------------------------------
struct DsRequest {
    std::uint64_t options;
    void* destination;
    std::uint64_t page_offset;
    std::uint32_t destination_size;
    std::uint32_t pad0;
    const void* source;
    std::uint64_t offset;
    std::uint32_t source_size;
    std::uint32_t intermediate_size;
    std::uint64_t tag;
    const char* name;
};
static_assert(sizeof(DsRequest) == 0x48, "DirectStorage request layout");

struct DsQueueDesc {
    std::uint64_t source_type;
    std::uint16_t capacity;
    std::int8_t priority;
    const char* name;
    std::uint64_t unknown;
};

using GetFactoryFn = HRESULT (*)(const GUID*, void**);
using OpenFileFn = HRESULT (*)(void*, const wchar_t*, const GUID*, void**);
using CreateQueueFn = HRESULT (*)(void*, const DsQueueDesc*, const GUID*, void**);
using EnqueueFn = void (*)(void*, const DsRequest*);

std::atomic<OpenFileFn> g_open_file{nullptr};
std::atomic<EnqueueFn> g_enqueue{nullptr};
void** g_open_file_slot = nullptr;
void** g_enqueue_slot = nullptr;
std::mutex g_swap_mx;

void swap_tables();

bool ends_with(const wchar_t* path, const std::string& tail_ascii) {
    if (path == nullptr) {
        return false;
    }
    const std::wstring tail = widen_ascii(tail_ascii);
    const std::size_t n = std::wcslen(path);
    const std::size_t m = tail.size();
    if (n <= m || path[n - m - 1] != L'\\') {
        return false;
    }
    return _wcsicmp(path + n - m, tail.c_str()) == 0;
}

HRESULT ds_open_file(void* factory, const wchar_t* path, const GUID* iid, void** obj) {
    const HRESULT hr = g_open_file.load()(factory, path, iid, obj);
    if (SUCCEEDED(hr) && path != nullptr && obj != nullptr && *obj != nullptr) {
        for (auto& pool : g_pools) {
            const PoolPlan& plan = pool->plan;
            if (ends_with(path, plan.rel) && (plan.in_pack || std::wcsstr(path, L"\\pack\\") == nullptr)) {
                pool->file_object.store(*obj, std::memory_order_release);
                log_line("the game opened " + narrow(path));
                break;
            }
        }
    }
    return hr;
}

void serve(void* queue, const DsRequest* r, const void* bytes, std::uint32_t size) {
    DsRequest mine = *r;
    mine.options = (r->options & ~kZlibFlag) | kMemorySourceFlag;
    mine.source = bytes;
    mine.offset = 0;
    mine.source_size = size;
    mine.intermediate_size = 0;
    g_enqueue.load()(queue, &mine);
}

void ds_enqueue(void* queue, const DsRequest* r) {
    if (r != nullptr && r->source != nullptr && (r->options & kMemorySourceFlag) == 0u) {
        for (auto& pool : g_pools) {
            PoolState& p = *pool;
            if (r->source != p.file_object.load(std::memory_order_acquire)) {
                continue;
            }
            const PoolPlan& plan = p.plan;
            const std::uint64_t n1 = plan.keys.size();
            const std::uint64_t records_at = plan.etpf + 16u;
            const std::uint64_t keys_at = records_at + n1 * 16u;
            if (r->offset == plan.etpf && r->destination_size == 16u) {
                // The game has its chunk table and is about to read the index: swap in the longer table now.
                if (!p.swapped.load(std::memory_order_acquire)) {
                    std::lock_guard<std::mutex> lock(g_swap_mx);
                    if (!p.swapped.load(std::memory_order_relaxed)) {
                        swap_tables();
                    }
                }
                serve(queue, r, plan.header.data(), 16u);
                return;
            }
            if (r->offset == records_at && r->destination_size == n1 * 16u) {
                serve(queue, r, plan.records.data(), static_cast<std::uint32_t>(n1 * 16u));
                log_line("served the texture records of " + plan.rel);
                return;
            }
            if (r->offset == keys_at && r->destination_size == n1 * 8u) {
                serve(queue, r, plan.keys.data(), static_cast<std::uint32_t>(n1 * 8u));
                p.keys_served.store(GetTickCount64(), std::memory_order_release);
                log_line("served the keys of " + plan.rel);
                return;
            }
            if (r->offset >= plan.file_size && r->offset < plan.file_size + plan.region.size()) {
                const std::uint64_t at = r->offset - plan.file_size;
                if ((r->options & kZlibFlag) == 0u && r->source_size == r->destination_size &&
                    at + r->destination_size <= plan.region.size()) {
                    if (p.reads.fetch_add(1) == 0) {
                        log_line("the game read new texture data from " + plan.rel);
                    }
                    static std::atomic<int> logged{0};
                    if (logged.fetch_add(1) < 64) {
                        std::uint64_t key = 0;
                        std::uint64_t part = 0;
                        for (const PoolPlan::Span& span : plan.spans) {
                            if (at >= span.at && at < span.at + span.size) {
                                key = span.key;
                                part = at - span.at;
                                break;
                            }
                        }
                        log_line(format("read %016llX: bytes %llu-%llu of its data",
                                        static_cast<unsigned long long>(key),
                                        static_cast<unsigned long long>(part),
                                        static_cast<unsigned long long>(part + r->destination_size)));
                    }
                    serve(queue, r, plan.region.data() + at, r->destination_size);
                    return;
                }
                log_line(format("a read of new data this plugin cannot answer: %s offset 0x%llX, %u -> %u bytes, options 0x%llX",
                                plan.rel.c_str(), static_cast<unsigned long long>(r->offset), r->source_size,
                                r->destination_size, static_cast<unsigned long long>(r->options)));
            }
            break;
        }
    }
    g_enqueue.load()(queue, r);
}

HRESULT seh_get_factory(GetFactoryFn fn, void** o) {
    __try {
        return fn(&kFactoryIid, o);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return E_FAIL;
    }
}

HRESULT seh_create_queue(CreateQueueFn fn, void* factory, const DsQueueDesc* desc, void** o) {
    __try {
        return fn(factory, desc, nullptr, o);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return E_FAIL;
    }
}

bool patch_slot(void** slot, void* fn) {
    DWORD prot = 0;
    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prot) == 0) {
        return false;
    }
    InterlockedExchangePointer(slot, fn);
    DWORD ignored = 0;
    VirtualProtect(slot, sizeof(void*), prot, &ignored);
    FlushInstructionCache(GetCurrentProcess(), slot, sizeof(void*));
    return true;
}

std::string install_ds_hooks() {
    auto* const iat = reinterpret_cast<void**>(g_game + kGetFactoryIatRva);
    if (!readable_ptr(iat, sizeof(void*), false)) {
        return "the game's DirectStorage import is not readable";
    }
    auto* const get_factory = reinterpret_cast<GetFactoryFn>(*iat);
    if (!readable_ptr(reinterpret_cast<void*>(get_factory), 1, true)) {
        return "DirectStorage is not set up yet";
    }
    void* factory = nullptr;
    if (FAILED(seh_get_factory(get_factory, &factory)) || !readable_ptr(factory, sizeof(void*), false)) {
        return "DirectStorage did not hand out its factory";
    }
    auto** const fm = *static_cast<void***>(factory);
    if (!readable_ptr(fm, sizeof(void*) * (kCreateQueueSlot + 1), false)) {
        return "DirectStorage's factory looks different";
    }
    const DsQueueDesc desc{0, 16, 0, "vise-textures", 1};
    void* queue = nullptr;
    auto* const create_queue = reinterpret_cast<CreateQueueFn>(fm[kCreateQueueSlot]);
    if (!readable_ptr(reinterpret_cast<void*>(create_queue), 1, true) ||
        FAILED(seh_create_queue(create_queue, factory, &desc, &queue)) ||
        !readable_ptr(queue, sizeof(void*), false)) {
        return "DirectStorage did not make a queue";
    }
    auto** const qm = *static_cast<void***>(queue);
    if (!readable_ptr(qm, sizeof(void*) * (kEnqueueSlot + 1), false) ||
        !readable_ptr(reinterpret_cast<void*>(qm[kEnqueueSlot]), 1, true) ||
        !readable_ptr(reinterpret_cast<void*>(fm[kOpenFileSlot]), 1, true)) {
        return "DirectStorage's queue looks different";
    }
    g_enqueue.store(reinterpret_cast<EnqueueFn>(qm[kEnqueueSlot]));
    g_open_file.store(reinterpret_cast<OpenFileFn>(fm[kOpenFileSlot]));
    if (!patch_slot(&fm[kOpenFileSlot], reinterpret_cast<void*>(&ds_open_file))) {
        return "cannot change DirectStorage's file method";
    }
    g_open_file_slot = &fm[kOpenFileSlot];
    if (!patch_slot(&qm[kEnqueueSlot], reinterpret_cast<void*>(&ds_enqueue))) {
        patch_slot(g_open_file_slot, reinterpret_cast<void*>(g_open_file.load()));
        g_open_file_slot = nullptr;
        return "cannot change DirectStorage's queue method";
    }
    g_enqueue_slot = &qm[kEnqueueSlot];
    return {};
}

void remove_ds_hooks() {
    if (g_enqueue_slot != nullptr && *g_enqueue_slot == reinterpret_cast<void*>(&ds_enqueue)) {
        patch_slot(g_enqueue_slot, reinterpret_cast<void*>(g_enqueue.load()));
    }
    if (g_open_file_slot != nullptr && *g_open_file_slot == reinterpret_cast<void*>(&ds_open_file)) {
        patch_slot(g_open_file_slot, reinterpret_cast<void*>(g_open_file.load()));
    }
    g_enqueue_slot = nullptr;
    g_open_file_slot = nullptr;
}

// ---- longer chunk tables --------------------------------------------------------------------------
bool swap_one(PoolState& pool, std::uint8_t* rec) {
    const PoolPlan& plan = pool.plan;
    const std::uint64_t table = word_at(rec + 32);
    const std::uint64_t count = word_at(rec + 40);
    if (static_cast<std::uint32_t>(count) != plan.chunk_count ||
        !readable_ptr(reinterpret_cast<const void*>(table), static_cast<std::size_t>(plan.chunk_count) * 8u, false)) {
        return false;
    }
    for (const std::uint32_t k : {0u, 1u, plan.chunk_count / 2u, plan.chunk_count - 1u}) {
        if (word_at(reinterpret_cast<const std::uint8_t*>(table) + static_cast<std::size_t>(k) * 8u) != plan.stock_chunks[k]) {
            return false;
        }
    }
    const std::size_t words = plan.new_chunks.size();
    auto* const new_table = static_cast<std::uint64_t*>(VirtualAlloc(nullptr, words * 8u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (new_table == nullptr) {
        return false;
    }
    std::memcpy(new_table, plan.new_chunks.data(), words * 8u);
    // Kept for the life of the process: game threads may still read the old/new table during a swap.
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(rec + 32), static_cast<LONG64>(reinterpret_cast<std::uint64_t>(new_table)));
    InterlockedExchange(reinterpret_cast<volatile LONG*>(rec + 40), static_cast<LONG>(words));
    if (word_at(rec + 8) == plan.virtual_size) {
        InterlockedExchange64(reinterpret_cast<volatile LONG64*>(rec + 8), static_cast<LONG64>(plan.new_virtual_size));
    }
    log_line("swapped the chunk table of " + plan.rel);
    return true;
}

void swap_tables() {
    std::vector<PoolState*> want;
    for (auto& pool : g_pools) {
        if (!pool->swapped.load(std::memory_order_relaxed) && pool->file_object.load(std::memory_order_acquire) != nullptr) {
            want.push_back(pool.get());
        }
    }
    if (want.empty()) {
        return;
    }
    const ULONGLONG start = GetTickCount64();
    constexpr std::size_t kWindow = 1u << 20;
    static std::vector<std::uint8_t> buf(kWindow);
    std::uintptr_t cursor = 0x10000u;
    MEMORY_BASIC_INFORMATION mbi{};
    std::size_t left = want.size();
    while (left > 0 && !g_stop.load(std::memory_order_relaxed) &&
           VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &mbi, sizeof(mbi)) != 0) {
        const auto base = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const auto end = base + mbi.RegionSize;
        if (end <= cursor) {
            break;
        }
        cursor = end;
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_PRIVATE || (mbi.Protect & 0xFFu) != PAGE_READWRITE ||
            (mbi.Protect & (PAGE_GUARD | PAGE_WRITECOMBINE | PAGE_NOCACHE)) != 0u) {
            continue;
        }
        for (std::uintptr_t at = base; at < end && left > 0; at += kWindow) {
            const std::size_t n = std::min<std::size_t>(kWindow, static_cast<std::size_t>(end - at));
            if (reinterpret_cast<const std::uint8_t*>(at) == buf.data() ||
                !safe_copy(buf.data(), reinterpret_cast<const void*>(at), n)) {
                continue;
            }
            for (std::size_t i = 0; i + 48 <= n; i += 8u) {
                std::uint64_t v = 0;
                std::memcpy(&v, buf.data() + i, sizeof(v));
                for (PoolState* p : want) {
                    if (!p->swapped.load(std::memory_order_relaxed) &&
                        v == reinterpret_cast<std::uint64_t>(p->file_object.load(std::memory_order_acquire)) &&
                        swap_one(*p, reinterpret_cast<std::uint8_t*>(at + i))) {
                        p->swapped.store(true, std::memory_order_release);
                        --left;
                    }
                }
            }
        }
    }
    log_line(format("looked for %zu pool record(s) in %.1f s; %zu not found yet", want.size(),
                    static_cast<double>(GetTickCount64() - start) / 1000.0, left));
}

void worker() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    std::string error = "not tried";
    for (int tries = 0; !g_stop.load(std::memory_order_relaxed) && tries < 120; ++tries) {
        error = install_ds_hooks();
        if (error.empty()) {
            break;
        }
        for (int i = 0; i < 10 && !g_stop.load(std::memory_order_relaxed); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    if (!error.empty()) {
        log_line("DirectStorage hook not active: " + error + "; texture files in mods/textures were not applied");
        return;
    }
    log_line(format("watching DirectStorage from %.1f s", secs()));
    int retries = 0;
    ULONGLONG last_report = GetTickCount64();
    while (!g_stop.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        bool pending = false;
        for (auto& pool : g_pools) {
            const ULONGLONG served = pool->keys_served.load(std::memory_order_acquire);
            if (!pool->swapped.load(std::memory_order_acquire) && served != 0 && GetTickCount64() - served >= 1000u) {
                pending = true;
            }
        }
        if (pending && retries < 30) {
            ++retries;
            {
                std::lock_guard<std::mutex> lock(g_swap_mx);
                swap_tables();
            }
            for (int i = 0; i < 20 && !g_stop.load(std::memory_order_relaxed); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
        if (GetTickCount64() - last_report >= 120000u) {
            last_report = GetTickCount64();
            std::string status = "status:";
            for (auto& pool : g_pools) {
                const PoolPlan& plan = pool->plan;
                status += format(" [%s: index %s, table %s, %d reads]", plan.rel.c_str(),
                                 pool->keys_served.load(std::memory_order_relaxed) != 0 ? "served" : "not read yet",
                                 pool->swapped.load(std::memory_order_relaxed) ? "swapped" : "NOT swapped",
                                 pool->reads.load(std::memory_order_relaxed));
            }
            log_line(status);
        }
    }
}

std::filesystem::path exe_dir() {
    wchar_t path[MAX_PATH * 4u]{};
    const DWORD len = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (len == 0u || len >= std::size(path)) {
        return {};
    }
    return std::filesystem::path(path).parent_path();
}

bool has_game_data(const std::filesystem::path& folder) {
    if (folder.empty()) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::is_directory(folder / L"data" / L"ttdb", ec);
}

std::filesystem::path find_game_root(const std::filesystem::path& base_dir) {
    const std::filesystem::path from_exe = exe_dir();
    if (has_game_data(from_exe)) {
        return from_exe;
    }
    if (base_dir.has_parent_path()) {
        const std::filesystem::path sibling = base_dir.parent_path() / L"game";
        if (has_game_data(sibling)) {
            return sibling;
        }
    }
    return std::filesystem::path(kGameFolderFallback);
}

bool read_small_file(const std::filesystem::path& path, std::vector<std::uint8_t>& out) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > (1ull << 30)) {
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return in && static_cast<std::size_t>(in.gcount()) == out.size();
}

void scan_dgtex(const std::filesystem::path& base_dir, StockPoolReader& reader) {
    namespace fs = std::filesystem;
    const fs::path textures_dir = base_dir / L"mods" / L"textures";
    std::vector<fs::path> paths;
    std::error_code ec;
    if (fs::is_directory(textures_dir, ec)) {
        fs::recursive_directory_iterator it(textures_dir, fs::directory_options::skip_permission_denied, ec);
        const fs::recursive_directory_iterator end;
        for (; !ec && it != end && paths.size() < 4096u; it.increment(ec)) {
            std::error_code fec;
            if (!it->is_regular_file(fec)) {
                continue;
            }
            std::wstring ext = it->path().extension().wstring();
            for (wchar_t& c : ext) {
                if (c >= L'A' && c <= L'Z') {
                    c = static_cast<wchar_t>(c - L'A' + L'a');
                }
            }
            if (ext == L".dgtex") {
                paths.push_back(it->path());
            }
        }
    }
    std::sort(paths.begin(), paths.end());
    log_line("textures folder: " + narrow(textures_dir.wstring()) + " (" + std::to_string(paths.size()) + " .dgtex file(s))");
    if (paths.empty()) {
        log_line("standby: no .dgtex texture files in mods/textures (put texture-add files there to apply them)");
        return;
    }

    std::vector<NamedDgtex> valid;
    valid.reserve(paths.size());
    for (const fs::path& path : paths) {
        std::vector<std::uint8_t> bytes;
        if (!read_small_file(path, bytes)) {
            log_line(narrow(path.filename().wstring()) + ": cannot read it; skipped");
            continue;
        }
        NamedDgtex entry;
        entry.file = narrow(path.filename().wstring());
        const std::string why = parse_dgtex(bytes, entry.file, entry.item);
        if (!why.empty()) {
            log_line(entry.file + ": " + why + "; skipped");
            continue;
        }
        valid.push_back(std::move(entry));
    }

    std::vector<PoolPlan> plans;
    std::vector<std::string> plan_log;
    const std::string error = plan_all(valid, reader, plans, plan_log);
    for (std::string& line : plan_log) {
        log_line(std::move(line));
    }
    if (!error.empty()) {
        log_line("doing nothing: " + error);
        return;
    }
    g_pools.clear();
    g_pools.reserve(plans.size());
    for (PoolPlan& plan : plans) {
        auto state = std::make_unique<PoolState>();
        state->plan = std::move(plan);
        g_pools.push_back(std::move(state));
    }
    log_line("applying " + std::to_string(g_pools.size()) + " pool(s) of texture changes");
    g_stop.store(false, std::memory_order_release);
    g_thread = std::thread(worker);
}

}  // namespace

void start(const std::filesystem::path& base_dir, const TargetImage& target) {
    g_t0 = GetTickCount64();
    g_pools.clear();
    {
        std::lock_guard<std::mutex> lock(g_log_mx);
        g_log_lines.clear();
    }
    log_line(std::string("vise-textures 0.1.0 loaded (GTA VI 1.0.2.1 / VISE)"));
    if (!target.available) {
        log_line("no matched game image from VISE; standby (nothing hooked)");
        return;
    }
    if (target.build != "1.0.2.1" || target.image_size != kExpectedImageSize ||
        target.timestamp != kExpectedTimestamp || target.base == 0) {
        log_line("DirectStorage texture-add is only known for GTA VI 1.0.2.1; this image is build '" +
                 target.build + "'; standby (nothing hooked)");
        return;
    }
    g_game = target.base;
    const std::filesystem::path game_root = find_game_root(base_dir);
    log_line("game folder: " + narrow(game_root.wstring()));
    if (!has_game_data(game_root)) {
        log_line("game folder has no data\\ttdb; standby (nothing hooked)");
        return;
    }
    StockPoolReader reader = [game_root](const std::string& rel, StockPool& out) {
        return read_stock_pool_file(game_root, rel, out);
    };
    scan_dgtex(base_dir, reader);
}

void stop() {
    g_stop.store(true, std::memory_order_release);
    if (g_thread.joinable()) {
        g_thread.join();
    }
    remove_ds_hooks();
    // Planned pools stay allocated for the process lifetime: a game thread may still be
    // inside a detour that read a vtable slot just before the hooks were restored.
}

void drain_logs(std::vector<std::string>& out) {
    std::lock_guard<std::mutex> lock(g_log_mx);
    constexpr std::size_t kMaxPerTick = 24;
    for (std::size_t i = 0; i < kMaxPerTick && !g_log_lines.empty(); ++i) {
        out.push_back(std::move(g_log_lines.front()));
        g_log_lines.pop_front();
    }
}

}  // namespace vise_textures
