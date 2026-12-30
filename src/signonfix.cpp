/*
    /ᐠ. ｡.ᐟ\ᵐᵉᵒʷˎˊ˗
    Credits: NeDIAD

    © Copyright 2026 NeDIAD | GNU/GPL-3.0 License
*/

#define _GNU_SOURCE 1
#include <ISmmPlugin.h>

#include <dlfcn.h>
#include <link.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "signon.h"

// No libstdc++ dependency.
void* operator new(size_t size) {
    if (void* memory = malloc(size ? size : 1)) return memory;
    abort();
}
void operator delete(void* memory) noexcept { free(memory); }
void operator delete(void* memory, size_t) noexcept { free(memory); }

static_assert(sizeof(void*) == 4, "Linux i386 only");

PLUGIN_GLOBALVARS();

// CGameClient vtable slots
SH_DECL_MANUALHOOK0_void(Reconnect, 14, 0, 0);
SH_DECL_MANUALHOOK1(ExecuteStringCommand, 25, 0, 0, bool, const char*);
SH_DECL_MANUALHOOK2(SetSignonState, 80, 0, 0, bool, int, int);
// ServerGameDLL005 and GameMovement001
SH_DECL_MANUALHOOK1_void(GameFrame, 4, 0, 0, bool);
SH_DECL_MANUALHOOK2_void(ProcessMovement, 2, 0, 0, void*, void*);

namespace {
// engine.so Build ID 95e103de0d20a070ffb3c0340e7e8397feca360d
constexpr unsigned char kBuildId[20] = {
    0x95,0xe1,0x03,0xde,0x0d,0x20,0xa0,0x70,0xff,0xb3,
    0xc0,0x34,0x0e,0x7e,0x83,0x97,0xfe,0xca,0x36,0x0d
};
constexpr uintptr_t kVtable = 0x508230; // CGameClient
constexpr size_t kSlot = 0x70;
constexpr size_t kState = 0x210;
constexpr size_t kEdict = 0x454;
constexpr unsigned kGetName = 7, kGetNetworkId = 11, kDisconnect = 15, kExecuteString = 25;
constexpr unsigned kBaseEntityToEdict = 4; // ServerGameEnts001
constexpr int kMaxClients = 256;

using Print = void (*)(const char*, ...);
Print warning = nullptr;

struct Client {
    void* client = nullptr; // set only while its gate is waiting
    signon::Gate gate;
};
Client clients[kMaxClients];
void* entities = nullptr;

template<class F>
F method(void* object, unsigned slot) {
    return reinterpret_cast<F>((*static_cast<void***>(object))[slot]);
}

int field(void* client, size_t offset) {
    int value;
    memcpy(&value, static_cast<char*>(client) + offset, sizeof value);
    return value;
}

Client* find(void* client) {
    const int slot = field(client, kSlot);
    return slot >= 0 && slot < kMaxClients ? &clients[slot] : nullptr;
}

const char* name(void* client) { return method<const char* (*)(void*)>(client, kGetName)(client); }
const char* steamid(void* client) { return method<const char* (*)(void*)>(client, kGetNetworkId)(client); }

struct Engine {
    uintptr_t factory, base;
    const char* name;
};

bool hasBuildId(const dl_phdr_info& info) {
    for (unsigned i = 0; i < info.dlpi_phnum; ++i) {
        const auto& ph = info.dlpi_phdr[i];
        if (ph.p_type != PT_NOTE) continue;
        const auto* p = reinterpret_cast<const unsigned char*>(info.dlpi_addr + ph.p_vaddr);
        for (size_t left = ph.p_memsz; left >= sizeof(Elf32_Nhdr);) {
            Elf32_Nhdr h;
            memcpy(&h, p, sizeof h);
            const uint64_t names = (uint64_t(h.n_namesz) + 3) & ~uint64_t(3);
            const uint64_t size = sizeof h + names + ((uint64_t(h.n_descsz) + 3) & ~uint64_t(3));
            if (size > left) break;
            if (h.n_type == NT_GNU_BUILD_ID && h.n_namesz == 4 && h.n_descsz == sizeof kBuildId &&
                !memcmp(p + sizeof h, "GNU", 4))
                return !memcmp(p + sizeof h + names, kBuildId, sizeof kBuildId);
            p += size;
            left -= size;
        }
    }
    return false;
}

int findEngine(dl_phdr_info* info, size_t, void* out) {
    auto& engine = *static_cast<Engine*>(out);
    for (unsigned i = 0; i < info->dlpi_phnum; ++i) {
        const auto& ph = info->dlpi_phdr[i];
        const uintptr_t start = info->dlpi_addr + ph.p_vaddr;
        if (ph.p_type != PT_LOAD || engine.factory < start || engine.factory - start >= ph.p_memsz)
            continue;
        if (hasBuildId(*info)) {
            engine.base = info->dlpi_addr;
            engine.name = info->dlpi_name;
        }
        return 1;
    }
    return 0;
}

class SignonFix final : public ISmmPlugin, public IMetamodListener {
public:
    bool Load(PluginId id, ISmmAPI* ismm, char* error, size_t maxlen, bool) override {
        PLUGIN_SAVEVARS();
        auto fail = [=](const char* message) {
            snprintf(error, maxlen, "%s", message);
            return false;
        };

        Engine engine{reinterpret_cast<uintptr_t>(ismm->GetEngineFactory(false)), 0, nullptr};
        dl_iterate_phdr(findEngine, &engine);
        if (!g_SHPtr || !engine.name) return fail("Unsupported engine.so, expected CS:GO 2023 i386 (95e103de)");

        auto* vtable = reinterpret_cast<uintptr_t*>(engine.base + kVtable);
        void* module = dlopen(engine.name, RTLD_NOLOAD | RTLD_NOW);
        if (module) {
            warning = reinterpret_cast<Print>(dlsym(module, "Warning"));
            dlclose(module);
        }
        if (!warning) return fail("Cannot find the console logger");

        auto server = ismm->GetServerFactory(false);
        void* game = server ? server("ServerGameDLL005", nullptr) : nullptr;
        void* movement = server ? server("GameMovement001", nullptr) : nullptr;
        entities = server ? server("ServerGameEnts001", nullptr) : nullptr;
        if (!game || !movement || !entities) return fail("Missing server interface");

        hooks_[0] = SH_ADD_MANUALDVPHOOK(Reconnect, vtable, SH_MEMBER(this, &SignonFix::onReconnect), false);
        hooks_[1] = SH_ADD_MANUALDVPHOOK(ExecuteStringCommand, vtable, SH_MEMBER(this, &SignonFix::onCommand), false);
        hooks_[2] = SH_ADD_MANUALDVPHOOK(SetSignonState, vtable, SH_MEMBER(this, &SignonFix::onState), true);
        hooks_[3] = SH_ADD_MANUALHOOK(GameFrame, game, SH_MEMBER(this, &SignonFix::onFrame), true);
        hooks_[4] = SH_ADD_MANUALHOOK(ProcessMovement, movement, SH_MEMBER(this, &SignonFix::onMove), true);
        for (int hook : hooks_)
            if (!hook) { detach(); return fail("Failed to attach all hooks"); }
        ismm->AddListener(this, this);
        return true;
    }

    bool Unload(char*, size_t) override { detach(); return true; }

    void onReconnect() {
        void* client = META_IFACEPTR(void);
        if (field(client, kState) != signon::Full) RETURN_META(MRES_IGNORED);

        warning("[SignonFix] %s (%s): in-game signon restart blocked\n", name(client), steamid(client));
        method<void (*)(void*, const char*)>(client, kDisconnect)(client, "Use \"retry\" to reconnect");
        RETURN_META(MRES_SUPERCEDE);
    }

    bool onCommand(const char* command) {
        void* client = META_IFACEPTR(void);
        auto* entry = find(client);
        if (!entry) RETURN_META_VALUE(MRES_IGNORED, true);
        const auto verdict = entry->gate.check(command);
        if (entry->gate.waiting()) entry->client = client;
        if (verdict == signon::Verdict::Run) RETURN_META_VALUE(MRES_IGNORED, true);
        if (verdict == signon::Verdict::Drop)
            warning("[SignonFix] %s (%s): spawn position change blocked\n", name(client), steamid(client));
        RETURN_META_VALUE(MRES_SUPERCEDE, true);
    }

    bool onState(int state, int) {
        void* client = META_IFACEPTR(void);
        if (auto* entry = find(client)) {
            if (state < signon::Full) {
                entry->client = client;
                entry->gate.signon(state);
            } else if (state == signon::Full && field(client, kState) == signon::Full) {
                entry->gate.ready();
            }
        }
        RETURN_META_VALUE(MRES_IGNORED, true);
    }

    void onMove(void* player, void*) {
        void* edict = nullptr;
        for (auto& entry : clients) {
            if (!entry.gate.waiting() || !entry.client) continue;
            if (!edict && !(edict = method<void* (*)(void*, void*)>(entities, kBaseEntityToEdict)(entities, player)))
                break;
            void* own;
            memcpy(&own, static_cast<char*>(entry.client) + kEdict, sizeof own);
            if (own == edict) entry.gate.moved();
        }
        RETURN_META(MRES_IGNORED);
    }

    void onFrame(bool) {
        for (auto& entry : clients) {
            void* client = entry.client;
            if (!client || field(client, kState) != signon::Full) continue;
            entry.gate.release([client](const char* command) {
                method<bool (*)(void*, const char*)>(client, kExecuteString)(client, command);
            });
            if (!entry.gate.waiting()) entry.client = nullptr;
        }
        RETURN_META(MRES_IGNORED);
    }

    void OnLevelShutdown() override {
        for (auto& entry : clients) {
            entry.client = nullptr;
            entry.gate.reset();
        }
    }

    const char* GetAuthor() override { return "NeDIAD"; }
    const char* GetName() override { return "SignonFix"; }
    const char* GetDescription() override { return "Blocks the teleport + respawn signon exploit"; }
    const char* GetURL() override { return ""; }
    const char* GetLicense() override { return "GPL-3.0"; }
    const char* GetVersion() override { return "0.2.0"; }
    const char* GetDate() override { return "2026-12-27"; }
    const char* GetLogTag() override { return "SignonFix"; }

private:
    void detach() {
        for (int& hook : hooks_) {
            if (hook) SH_REMOVE_HOOK_ID(hook);
            hook = 0;
        }
    }
    int hooks_[5]{};
};

SignonFix plugin;
} // namespace

PLUGIN_EXPOSE(SignonFix, plugin);
