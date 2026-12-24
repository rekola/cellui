#include "TestFramework.h"

#include <cellui/CommandRegistry.h>
#include <cellui/KeyStroke.h>
#include <cellui/Keymap.h>

using namespace cellui;

namespace {
template <class... Args>
concept BindsKeys = requires(Keymap & map, Args... args) { map.bind(args...); };

template <class... Args>
concept ChecksBinding = requires(const Keymap & map, Args... args) { map.canBind(args...); };

template <class... Args>
concept BindsPrefix = requires(Keymap & map, Args... args) { map.bindPrefixed(args...); };

static_assert(BindsKeys<const char *, Command>);
static_assert(BindsKeys<Shortcut, Command> && !BindsKeys<Shortcut, const char *>);
static_assert(ChecksBinding<Shortcut, Command> && !ChecksBinding<Shortcut, const char *>);
static_assert(BindsKeys<KeymapProfile, const char *, Command>);
static_assert(BindsKeys<uint64_t, Command>);
static_assert(!BindsKeys<const char *, const char *>);
static_assert(!BindsKeys<std::string, std::string>);
static_assert(!BindsKeys<Command, const char *>);
static_assert(!BindsKeys<KeymapProfile, const char *, const char *>);
static_assert(!BindsKeys<uint64_t, const char *>);
static_assert(ChecksBinding<const char *, Command> && !ChecksBinding<const char *, const char *>);
static_assert(ChecksBinding<KeymapProfile, const char *, Command> && !ChecksBinding<KeymapProfile, const char *, const char *>);
static_assert(BindsPrefix<uint64_t, uint64_t, Command> && !BindsPrefix<uint64_t, uint64_t, const char *>);
static_assert(BindsPrefix<KeymapProfile, uint64_t, uint64_t, Command> && !BindsPrefix<KeymapProfile, uint64_t, uint64_t, const char *>);
}  // namespace

TEST(keystroke_pack_tells_modifiers_apart) {
  CHECK(KeyStroke::pack('x', true, false, false, false) != KeyStroke::pack('x', false, false, false, false));
  CHECK(KeyStroke::pack('x', false, true, false, false) != KeyStroke::pack('x', false, false, true, false));
  CHECK(KeyStroke::pack('x', false, false, false, true) != KeyStroke::pack('y', false, false, false, true));
}

TEST(registry_executes_and_completes_by_prefix) {
  CommandRegistry reg;
  int ran = 0;
  reg.define("set-mark", [&] { ran++; });
  reg.define("set-mode", [] {});
  CHECK(reg.has("set-mark"));
  CHECK(reg.execute("set-mark"));
  CHECK(ran == 1);
  CHECK(!reg.execute("nope"));
  CHECK(reg.matching("set-ma").size() == 1);
  CHECK(reg.matching("set-").size() == 2);
  reg.undefine("set-mark");
  CHECK(!reg.has("set-mark"));
  CHECK(reg.matching("set-").size() == 1);
}

TEST(keymap_binds_prefixes_and_checks_names) {
  CommandRegistry reg;
  reg.define("quit", [] {});
  Keymap map;
  auto cx = KeyStroke::pack('x', true, false, false, false);
  auto cc = KeyStroke::pack('c', true, false, false, false);
  map.bindPrefixed(cx, cc, Command{"quit"});
  CHECK(map.isPrefix(cx, KeymapProfile::TERMINAL));
  CHECK(!map.isPrefix(cc, KeymapProfile::TERMINAL));
  CHECK(map.lookup(cx, KeymapProfile::TERMINAL) == nullptr);
  CHECK(map.lookupPrefixed(cx, cc, KeymapProfile::TERMINAL) && *map.lookupPrefixed(cx, cc, KeymapProfile::TERMINAL) == Command{"quit"});
  CHECK(map.allBoundIn(reg));
  map.bind(cc, Command{"typo"});
  CHECK(!map.allBoundIn(reg));
}

TEST(keymap_all_bound_in_accepts_a_name_defined_in_any_of_several_registries) {
  CommandRegistry app, program;
  app.define("command-palette", "Opens the palette", [] {});
  program.define("save", "Saves", [] {});
  Keymap map;
  map.bind(KeyStroke::pack('x', false, true, false, false), Command{"command-palette"});
  map.bind(KeyStroke::pack('s', true, false, false, false), Command{"save"});
  CHECK(!map.allBoundIn(app) && !map.allBoundIn(program));
  CHECK(map.allBoundIn({&app, &program}));
}

TEST(keymap_profiles_keep_their_own_bindings) {
  using P = KeymapProfile;
  Keymap map;
  auto cy = KeyStroke::pack('y', true, false, false, false);
  auto cx = KeyStroke::pack('x', true, false, false, false);
  auto cs = KeyStroke::pack('s', true, false, false, false);
  map.bind(cy, Command{"shared"});
  map.bind(P::TERMINAL, cy, Command{"yank"});
  map.bind(P::DESKTOP, cx, Command{"cut"});
  map.bindPrefixed(P::TERMINAL, cx, cs, Command{"save"});
  // A profile's own binding wins over a shared one; the other profile still
  // sees the shared one.
  CHECK(*map.lookup(cy, P::TERMINAL) == Command{"yank"});
  CHECK(*map.lookup(cy, P::DESKTOP) == Command{"shared"});
  // A shortcut bound for one profile is unbound in the other, prefixes included.
  CHECK(map.lookup(cx, P::TERMINAL) == nullptr);
  CHECK(*map.lookup(cx, P::DESKTOP) == Command{"cut"});
  CHECK(map.isPrefix(cx, P::TERMINAL));
  CHECK(!map.isPrefix(cx, P::DESKTOP));
  CHECK(map.lookupPrefixed(cx, cs, P::DESKTOP) == nullptr);
}

TEST(keystroke_packs_an_input_like_its_fields) {
  Input in('x', 0, 0, false, false, true, false);
  CHECK(KeyStroke::pack(in) == KeyStroke::pack('x', true, false, false, false));
  CHECK(in.getTrueCaseId() == 'x');
  Input upper('x', 0, 0, false, true, false, false, Input::Kind::PRESS, 'X');
  CHECK(upper.getTrueCaseId() == 'X' && upper.getKind() == Input::Kind::PRESS);
}

TEST(keystroke_parse_reads_both_spellings_back) {
  using KeyStroke::pack;
  using KeyStroke::parse;
  CHECK(parse("q") == std::vector<uint64_t>{pack('q', false, false, false, false)});
  CHECK(parse("C-x C-c") == (std::vector<uint64_t>{pack('x', true, false, false, false), pack('c', true, false, false, false)}));
  CHECK(parse("M-x") == std::vector<uint64_t>{pack('x', false, true, false, false)});
  CHECK(parse("C-S-p") == std::vector<uint64_t>{pack('p', true, false, true, false)});
  CHECK(parse("Ctrl+Shift+P") == std::vector<uint64_t>{pack('p', true, false, true, false)});
  CHECK(parse("ctrl+q") == std::vector<uint64_t>{pack('q', true, false, false, false)});
  CHECK(parse("Ctrl++") == std::vector<uint64_t>{pack('+', true, false, false, false)});
  CHECK(parse("C--") == std::vector<uint64_t>{pack('-', true, false, false, false)});
  CHECK(parse("RET") == std::vector<uint64_t>{pack(Key::Enter, false, false, false, false)});
  CHECK(parse("Alt+Enter") == std::vector<uint64_t>{pack(Key::Enter, false, true, false, false)});
  CHECK(parse("C-S-Up") == std::vector<uint64_t>{pack(Key::Up, true, false, true, false)});
  CHECK(parse("F12") == std::vector<uint64_t>{pack(Key::F12, false, false, false, false)});
  CHECK(parse("ä") == std::vector<uint64_t>{pack(0xe4, false, false, false, false)});
  CHECK(parse("<") == std::vector<uint64_t>{pack('<', false, false, false, false)});
  CHECK(parse("Q") == std::vector<uint64_t>{pack('Q', false, false, false, false)});  // a bare capital is the character
  CHECK(parse("CapsLock") == std::vector<uint64_t>{pack(Key::CapsLock, false, false, false, false)});
  CHECK(parse("Hyper+x").empty());
  CHECK(parse("X-y").empty());
  CHECK(parse("Nonesuch").empty());
  CHECK(parse("").empty());
  // describe() reads back as itself.
  for (const char * keys : {"C-x C-s", "M-w", "C-S-Up", "q", "DEL", "F5", "CapsLock"}) CHECK(KeyStroke::describe(parse(keys), KeymapProfile::TERMINAL) == keys);
  for (const char * keys : {"Ctrl+S", "Ctrl+Shift+Z", "Alt+Enter", "PageDown"}) CHECK(KeyStroke::describe(parse(keys), KeymapProfile::DESKTOP) == keys);
}

TEST(keymap_binds_keys_as_written_and_names_the_simplest_binding) {
  Keymap map;
  CHECK(map.bind("q", Command{"quit"}));
  CHECK(map.bind(KeymapProfile::TERMINAL, "C-x C-c", Command{"quit"}));
  CHECK(map.bind(KeymapProfile::DESKTOP, "Ctrl+Q", Command{"quit"}));
  CHECK(*map.lookup(KeyStroke::pack('q', false, false, false, false), KeymapProfile::DESKTOP) == Command{"quit"});
  CHECK(*map.lookupPrefixed(KeyStroke::pack('x', true, false, false, false), KeyStroke::pack('c', true, false, false, false), KeymapProfile::TERMINAL) == Command{"quit"});
  CHECK(map.bindingFor("quit", KeymapProfile::TERMINAL) == "q");
  map.bind("C-s", Command{"save"});
  map.bind("C-x C-s", Command{"save"});
  CHECK(map.bindingFor("save", KeymapProfile::TERMINAL) == "C-s");
  CHECK(map.bindingFor("save", KeymapProfile::DESKTOP) == "Ctrl+S");
  CHECK(map.bindingFor("nothing", KeymapProfile::TERMINAL).empty());
  CHECK(map.canBind("q", Command{"quit"}));
  CHECK(!map.canBind("q", Command{"save"}));
  CHECK(!map.canBind(KeymapProfile::TERMINAL, "C-x", Command{"quit"}));
  CHECK(map.canBind(KeymapProfile::TERMINAL, "C-x C-s", Command{"save"}));
  CHECK(!map.canBind(KeymapProfile::TERMINAL, "C-x C-s", Command{"quit"}));
  CHECK(!map.canBind("q x", Command{"quit"}));
}

TEST(shortcut_describes_the_same_sequence_in_both_notations) {
  using P = KeymapProfile;
  const Shortcut save{"C-x C-s"};
  CHECK(save.describe(P::TERMINAL) == "C-x C-s");
  CHECK(save.describe(P::DESKTOP) == "Ctrl+X Ctrl+S");
  const Shortcut copy{"Ctrl+C"};
  CHECK(copy.describe(P::TERMINAL) == "C-c");
  CHECK(copy.describe(P::DESKTOP) == "Ctrl+C");
  const Shortcut profiles{.terminal = "Ctrl+X Ctrl+S", .desktop = "C-s"};
  CHECK(profiles.describe(P::TERMINAL) == "C-x C-s");
  CHECK(profiles.describe(P::DESKTOP) == "Ctrl+S");
  const Shortcut desktop_only{.desktop = "C-q"};
  CHECK(desktop_only.describe(P::TERMINAL).empty());
  CHECK(desktop_only.describe(P::DESKTOP) == "Ctrl+Q");
  CHECK(Shortcut{}.describe(P::TERMINAL).empty());
  CHECK(Shortcut{"invalid-key"}.describe(P::DESKTOP).empty());
  CHECK(Shortcut{"C-x C-s C-d"}.describe(P::TERMINAL).empty());
}

TEST(keymap_binds_profile_shortcuts_in_one_checked_step) {
  using P = KeymapProfile;
  Keymap map;
  const Command save{"save"}, quit{"quit"};
  CHECK(map.bind(Shortcut{.terminal = "C-x C-s", .desktop = "Ctrl+S"}, save));
  CHECK(map.bindingFor(save.name, P::TERMINAL) == "C-x C-s");
  CHECK(map.bindingFor(save.name, P::DESKTOP) == "Ctrl+S");
  const auto cs = KeyStroke::pack('s', true, false, false, false);
  const auto cx = KeyStroke::pack('x', true, false, false, false);
  CHECK(map.lookup(cs, P::TERMINAL) == nullptr);
  CHECK(map.lookup(cs, P::DESKTOP) && *map.lookup(cs, P::DESKTOP) == save);
  CHECK(map.lookupPrefixed(cx, cs, P::DESKTOP) == nullptr);
  CHECK(map.lookupPrefixed(cx, cs, P::TERMINAL) && *map.lookupPrefixed(cx, cs, P::TERMINAL) == save);

  // A conflict or invalid sequence in the second profile must not bind the first one.
  CHECK(!map.bind(Shortcut{.terminal = "q", .desktop = "Ctrl+S"}, quit));
  CHECK(!map.bind(Shortcut{.terminal = "q", .desktop = "invalid-key"}, quit));
  CHECK(map.bindingFor(quit.name, P::TERMINAL).empty());
  CHECK(map.bindingFor(quit.name, P::DESKTOP).empty());
  // Shared shortcuts must not be hidden by or conflict with a profile's binding or prefix.
  CHECK(!map.bind(Shortcut{"C-s"}, quit));
  CHECK(!map.bind(Shortcut{"C-x"}, quit));
  CHECK(!map.bind(Shortcut{.shared = "q", .desktop = "Ctrl+Q"}, quit));
  CHECK(map.bind(Shortcut{"q"}, quit));
  CHECK(map.bindingFor(quit.name, P::TERMINAL) == "q");
  CHECK(map.bindingFor(quit.name, P::DESKTOP) == "Q");

  const Command help{"help"};
  CHECK(map.bind(Shortcut{.desktop = "F1"}, help));
  CHECK(map.bindingFor(help.name, P::TERMINAL).empty());
  CHECK(map.bindingFor(help.name, P::DESKTOP) == "F1");
  CHECK(map.bind(Shortcut{}, Command{"unbound"}));
  CHECK(map.bindingFor("unbound", P::TERMINAL).empty());
}

TEST(command_registry_keeps_descriptions_and_indexes_a_redefined_name_once) {
  CommandRegistry registry;
  int runs = 0;
  registry.define("b-command", "Does b", [&] { runs += 1; });
  registry.define("a-command", [&] {});
  registry.define("b-command", [&] { runs += 10; });
  CHECK(registry.matching("b").size() == 1u);
  CHECK(registry.names() == (std::vector<std::string>{"a-command", "b-command"}));
  CHECK(registry.execute("b-command") && runs == 10);
  CHECK(registry.description("b-command") == "Does b");
  CHECK(registry.description("a-command").empty());
  registry.undefine("b-command");
  CHECK(registry.description("b-command").empty() && registry.names().size() == 1u);
}

TEST(command_registry_accepts_typed_actions_and_keeps_metadata_separate) {
  CommandRegistry registry;
  const Command open{"open"};
  std::string argument;
  registry.defineWithArgs(open, "Open a file", [&](const std::string & args) { argument = args; });
  CHECK(registry.has(open));
  CHECK(registry.description(open) == "Open a file");
  CHECK(registry.execute(open, "music.xml") && argument == "music.xml");
  CHECK(registry.execute(open) && argument.empty());
  registry.define(open, "Avaa tiedosto", [&] { argument = "opened"; });
  CHECK(registry.description(open) == "Avaa tiedosto");
  CHECK(registry.matching("op").size() == 1);
  CHECK(registry.execute(open) && argument == "opened");
  CHECK(!registry.execute(open, "music.xml"));
  registry.define(Command{}, [] {});
  CHECK(!registry.has(Command{}) && !registry.execute(Command{}));
}

TEST(keymap_binding_for_ignores_single_keys_that_are_used_as_prefixes) {
  Keymap map;
  map.bind("C-x", Command{"unreachable-in-terminal"});
  map.bind(KeymapProfile::TERMINAL, "C-x C-s", Command{"save"});
  CHECK(map.bindingFor(Command{"unreachable-in-terminal"}, KeymapProfile::TERMINAL).empty());
  CHECK(map.bindingFor(Command{"unreachable-in-terminal"}, KeymapProfile::DESKTOP) == "Ctrl+X");
}
