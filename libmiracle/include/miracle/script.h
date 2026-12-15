// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The scripting engine: a language in the shape of mIRC's, written for this
/// client.
///
/// A script is a file of aliases and event handlers:
///
///     alias hello { msg $chan Hello $1! }
///     on *:TEXT:!dice*:#:{ msg $chan $nick rolls $rand(1,6) }
///
/// The engine parses a script once, when it is loaded, into statements. What
/// a script says to do is fixed then: evaluating $identifiers and %variables
/// produces text and never code, so what somebody says on IRC can be an
/// argument to a command but never a command of its own. That rules out the
/// whole family of mIRC's double-evaluation holes, and it is why there is no
/// $eval and why /timer takes code rather than a string.
///
/// The engine knows nothing of IRC sessions or windows. It reaches the client
/// through a Host: to run a built-in command, show a line, answer an
/// identifier such as $me, or decide a condition such as "isop".
namespace miracle::script {

/// What a script runs with: where, and who or what set it off.
struct Context {
    /// Which network, opaque to the engine; the host knows what it means.
    std::uintptr_t connection = 0;
    /// The window output goes to by default: a channel, a nick, or empty for
    /// the status window. $target.
    std::string window;
    std::string nick;     ///< $nick: who did it.
    std::string address;  ///< $address: their user@host.
    std::string chan;     ///< $chan: the channel, when there is one.
    std::vector<std::string> args;  ///< $1, $2, … and $0, their count.
    /// Anything else the event knows, by identifier name: knick, newnick,
    /// numeric, rawmsg, topic, mode, opnick, vnick, …
    std::map<std::string, std::string> extra;
};

class Host {
public:
    virtual ~Host() = default;

    /// Runs one of the client's built-in commands with arguments already
    /// evaluated. False if the client has no command by that name.
    virtual bool command(std::string_view name, std::string_view args,
                         const Context& context) = 0;

    /// Shows a line locally, sending nothing. `window` is empty for the
    /// context's own window, "-s" for status, "-a" for the active window, or
    /// a channel or nick.
    virtual void echo(std::string_view window, std::string_view text,
                      const Context& context) = 0;

    /// Answers an identifier the engine does not know: $me, $server,
    /// $network, $active, $nick(#chan,N), … Nothing if the client does not
    /// know it either.
    virtual std::optional<std::string> identifier(std::string_view name,
                                                  const std::vector<std::string>& args,
                                                  const Context& context) {
        (void)name;
        (void)args;
        (void)context;
        return std::nullopt;
    }

    /// Decides a comparison the engine does not know: ison, isop, isvoice,
    /// ishop, isreg, ischan. Nothing if the client does not know it either.
    virtual std::optional<bool> condition(std::string_view op, std::string_view left,
                                          std::string_view right, const Context& context) {
        (void)op;
        (void)left;
        (void)right;
        (void)context;
        return std::nullopt;
    }

    /// A script went wrong. The text already says which script and line.
    virtual void error(std::string_view text, const Context& context) = 0;

    /// The global variables changed; the host may save them.
    virtual void globalsChanged() {}
};

class Engine {
public:
    explicit Engine(Host& host);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    struct LoadResult {
        bool ok = true;
        /// "name:line: what" for every problem found. With any, nothing of
        /// the script is installed.
        std::vector<std::string> errors;
        std::size_t aliases = 0;
        std::size_t handlers = 0;
    };

    /// Parses `source` and installs it as script `name`, in place of one of
    /// that name. Scripts are kept in the order they were first loaded,
    /// which is the order their handlers run in.
    LoadResult load(const std::string& name, std::string_view source);
    bool unload(std::string_view name);
    [[nodiscard]] bool isLoaded(std::string_view name) const;
    [[nodiscard]] std::vector<std::string> scripts() const;

    [[nodiscard]] bool hasAlias(std::string_view name) const;
    /// Every alias, as "name (script)".
    [[nodiscard]] std::vector<std::string> describeAliases() const;
    /// Every handler, as "on EVENT:match:where (script:line)".
    [[nodiscard]] std::vector<std::string> describeHandlers() const;

    /// Runs the handlers for `event` (TEXT, JOIN, INPUT, RAW, …). `text` is
    /// what a TEXT, ACTION, NOTICE, INPUT or RAW handler's match is tried
    /// against. In each script only the first handler that matches runs, as
    /// in mIRC. True if one of them said /halt or /haltdef: the client
    /// should then skip what it would have done.
    /// `onlyScript`, when given, limits it to that script: on LOAD and on
    /// UNLOAD are for the script being loaded or unloaded.
    bool fire(std::string_view event, const Context& context, std::string_view text = {},
              std::string_view onlyScript = {});

    /// Runs a command typed by the user: one of the engine's own (/echo,
    /// /set, /timer, …) or an alias. `args` is taken as it was typed unless
    /// `evaluate` says otherwise, which is what "//" asks for. False if
    /// there is no such command here.
    bool runCommand(std::string_view name, std::string_view args, const Context& context,
                    bool evaluate = false);

    /// Whether runCommand would know `name`.
    [[nodiscard]] bool knowsCommand(std::string_view name) const;

    /// Runs a piece of script as if it were an alias body. Used by tests,
    /// and reports a syntax error through the host.
    bool execute(std::string_view code, const Context& context);

    /// Evaluates $identifiers and %variables in `text`.
    [[nodiscard]] std::string evaluate(std::string_view text, const Context& context);

    // --- variables ---------------------------------------------------------

    /// The global variables, by name without the %.
    [[nodiscard]] const std::map<std::string, std::string>& globals() const;
    void setGlobals(std::map<std::string, std::string> globals);
    /// One "%name value" per line, and back.
    [[nodiscard]] static std::string formatGlobals(const std::map<std::string, std::string>& globals);
    [[nodiscard]] static std::map<std::string, std::string> parseGlobals(std::string_view text);

    // --- timers ------------------------------------------------------------

    /// Runs every timer that is due by `now`.
    void runTimers(std::chrono::steady_clock::time_point now);
    /// When the next timer is due, if any is set.
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> nextTimer() const;
    /// Stops every timer started on `connection`, as when a network closes.
    void stopTimers(std::uintptr_t connection);

    /// How many statements one event or command may run before it is
    /// stopped as runaway: a script runs on the interface's thread, and an
    /// endless /while would otherwise freeze the client.
    void setStepLimit(std::size_t steps);

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

/// Wildcard match as mIRC does it: * any run, ? any one character, case
/// ignored.
[[nodiscard]] bool wildcardMatch(std::string_view pattern, std::string_view text);

/// $calc's arithmetic: + - * / % ^ and parentheses. Nothing on an error.
[[nodiscard]] std::optional<double> calculate(std::string_view expression);

/// A number as $calc shows it: no decimals when it is whole, at most six.
[[nodiscard]] std::string formatNumber(double value);

}  // namespace miracle::script
