#pragma once
#include <stddef.h>
#include <string.h>

namespace signon {

enum State { Connected = 2, Full = 6 };

inline bool sameLetters(const char* text, const char* word) {
    for (; *word; ++text, ++word)
        if ((*text | 0x20) != *word) return false;
    return true;
}

// Searches the whole string: the engine tokenizer skips quotes and comments,
// so checking only the beginning would be easy to dodge.
inline bool contains(const char* text, const char* word) {
    if (!text) return false;
    for (; *text; ++text)
        if (sameLetters(text, word)) return true;
    return false;
}

inline bool isJoin(const char* command) {
    return contains(command, "joingame") || contains(command, "jointeam") || contains(command, "joinclass");
}

inline bool isGoto(const char* command) {
    if (!command) return false;
    for (; *command; ++command)
        if (sameLetters(command, "spec") && command[4] == '_' && sameLetters(command + 5, "goto")) return true;
    return false;
}

enum class Verdict { Run, Hold, Drop };

class Gate {
public:
    void signon(int state) {
        waiting_ = true;
        ready_ = moved_ = false;
        if (state == Connected) {
            count_ = 0;
            reported_ = false;
        }
    }
    void ready() { ready_ = true; } // the client confirmed SIGNONSTATE_FULL
    void moved() { if (waiting_ && ready_) moved_ = true; }
    void reset() { waiting_ = ready_ = moved_ = false; count_ = 0; }
    bool waiting() const { return waiting_; }

    Verdict check(const char* command) {
        if (isGoto(command)) {
            if (waiting_ || isJoin(command)) {
                const bool report = !reported_;
                reported_ = true;
                return report ? Verdict::Drop : Verdict::Hold;
            }
            waiting_ = ready_ = true;
            moved_ = false;
            return Verdict::Run;
        }
        if (!waiting_ || !isJoin(command)) return Verdict::Run;
        const size_t length = strlen(command);
        if (count_ < kCommands && length < kLength) memcpy(commands_[count_++], command, length + 1);
        return Verdict::Hold;
    }

    template<class Run>
    void release(Run run) {
        if (!waiting_ || !moved_) return;
        const size_t count = count_;
        reset();
        for (size_t i = 0; i < count; ++i) run(commands_[i]);
    }

private:
    static constexpr size_t kCommands = 4, kLength = 128;
    bool waiting_ = false; // clients already in game when the plugin loads are left alone
    bool ready_ = false, moved_ = false, reported_ = false;
    size_t count_ = 0;
    char commands_[kCommands][kLength]{};
};
} // namespace signon
