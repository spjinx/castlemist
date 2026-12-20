/// @file
/// @brief The command-line reference: every command and flag of gw2dat_cli,
///        gw2index and castlemist.exe, and every environment hook, as one table.
/// @ingroup core
///
/// One source of truth. `gw2dat_cli --help` and `gw2index --help` print it, and
/// the browser shell shows it (Help > Command-line reference), searches it from
/// the `>` command bar and builds its argument forms from it. gw2dat_cli refuses
/// a command the table does not have, and tests/test_cli_reference.cpp reads the
/// programs' sources and fails when a dispatched command, a flag a command reads
/// or an environment variable is missing here (or listed here and gone there).
///
/// Pure data and string building: no archive, no window.

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace castlemist::cli {

/// What a flag's value is, so a form can fill it in and a runner knows what a
/// command writes.
enum class Value {
    None,      ///< a switch: no value
    Text,
    Number,
    Choice,    ///< one of Flag::choices ("a|b|c")
    Dat,       ///< the Gw2.dat archive
    IndexDb,   ///< the index database gw2index builds
    Template,  ///< the struct template (gw2_packfile.json)
    FileId,    ///< one entry by its game file id
    BaseId,    ///< one entry by its base id (1-based)
    MftRow,    ///< one entry by its 0-based MFT row (base id - 1)
    Id,        ///< another id (an NPC, a content object, a colour...)
    InFile,    ///< a file the command reads
    InDir,     ///< a folder the command reads
    OutFile,   ///< a file the command writes
    OutDir,    ///< a folder the command writes into
    Secret,    ///< a secret (an API key): never offered by a form, never kept in a history
};

struct Flag {
    const char* name;         ///< "file-id" (typed as --file-id)
    Value value = Value::None;
    const char* hint = "";    ///< how the value reads in a synopsis: "N", "<png>", "a,b"
    const char* help = "";
    const char* fallback = "";///< what applies without the flag ("" when there is nothing to say)
    bool required = false;    ///< alone: must be given; in a one-of group: one of the group must
    int one_of = 0;           ///< flags of a command sharing a non-zero number are alternatives
    const char* choices = ""; ///< Value::Choice: "black|white|skirt|mirror"
};

struct Command {
    const char* program;      ///< "gw2dat_cli", "gw2index" or "castlemist"
    const char* name;         ///< "lookup", "history record"; "" for a program without commands
    const char* group;        ///< one of groups()
    const char* summary;      ///< one sentence
    const char* example;      ///< a whole command line
    std::vector<Flag> flags;
    bool writes = false;      ///< writes the files its OutFile / OutDir flags name
    bool online = false;      ///< may contact api.guildwars2.com
    const char* notes = "";   ///< anything else worth knowing ("" when nothing)
    const char* positional = ""; ///< arguments without a flag, as a synopsis shows them ("[Gw2.dat] [baseId]")
};

/// An environment variable one of the programs reads.
struct EnvHook {
    const char* name;         ///< "GW2_MAPWIN"
    const char* area;         ///< one of hook_areas()
    const char* value;        ///< what it is set to: "<fileId>", "1", "on|off"
    const char* help;
};

/// The groups, in the order the reference shows them.
const std::vector<const char*>& groups();
/// Every command of the three programs, grouped in groups() order.
const std::vector<Command>& commands();
/// @p program's command @p name ("" for gw2index and castlemist), or null.
const Command* find_command(std::string_view program, std::string_view name);
/// @p c's flag @p name (without dashes), or null.
const Flag* find_flag(const Command& c, std::string_view name);
/// True when @p program has a command whose name is @p word or starts with "@p word "
/// (gw2dat_cli's dispatch word: "history" for "history record").
bool has_dispatch_word(std::string_view program, std::string_view word);

/// "lookup --dat <Gw2.dat> (--file-id N | --base-id N | ...)": the command's
/// arguments, built from its flags (required first, alternatives in parentheses,
/// optional ones in brackets), without the program name.
std::string synopsis(const Command& c);
/// The same with every optional flag folded into "[options]", for one line of a list.
std::string brief_synopsis(const Command& c);
/// "gw2dat_cli lookup": the program and the command name.
std::string title(const Command& c);
/// How a flag reads in a synopsis: "--file-id N", "--full".
std::string flag_usage(const Flag& f);
/// False for a switch.
bool takes_value(const Flag& f);
/// True for a flag naming a file or a folder the command writes.
bool writes_path(const Flag& f);
/// "switch", "number", "out-dir"...: the kind's name in the JSON.
const char* value_name(Value v);

const std::vector<const char*>& hook_areas();
const std::vector<EnvHook>& env_hooks();
const EnvHook* find_env_hook(std::string_view name);

/// The table as one JSON document (UTF-8, no dependencies): what `--help` prints
/// under "commands" and "environment". @p program "" for all three programs.
std::string commands_json(std::string_view program);
std::string command_json(const Command& c);
std::string env_hooks_json();

} // namespace castlemist::cli
