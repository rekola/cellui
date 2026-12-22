#include <cellui/testing/Driver.h>

#include <cellui/TestBackend.h>
#include <cellui/Widget.h>

#include <deque>

namespace cellui::testing {

struct Driver::Impl {
  test::TestBackend * backend = nullptr;
  std::shared_ptr<ManualClock> clock = std::make_shared<ManualClock>();
  std::deque<std::function<void()>> scripts;
  Connection frame_hook;
};

namespace {

Widget * resolvePath(Widget & root, const std::vector<int> & path) {
  Widget * at = &root;
  for (int index : path) {
    const auto & kids = at->children();
    if (index < 0 || index >= static_cast<int>(kids.size())) return nullptr;
    at = kids[static_cast<size_t>(index)];
  }
  return at;
}

void collect(Widget & widget, std::vector<int> & path, const Target * within_root, std::vector<Target> & out, Role role) {
  SemanticInfo info = widget.semantics();
  if (info.role == role && info.role != Role::None) out.push_back(Target{path, info.role, info.name});
  const auto & kids = widget.children();
  for (size_t i = 0; i < kids.size(); i++) {
    path.push_back(static_cast<int>(i));
    collect(*kids[i], path, within_root, out, role);
    path.pop_back();
  }
}

const SemanticPart * findById(const std::vector<SemanticPart> & parts, const std::string & id) {
  for (const SemanticPart & part : parts) {
    if (part.id == id) return &part;
    if (const SemanticPart * inner = findById(part.children, id)) return inner;
  }
  return nullptr;
}

void collectParts(const std::vector<SemanticPart> & parts, Role role, std::string_view name, std::vector<const SemanticPart *> & out) {
  for (const SemanticPart & part : parts) {
    if (part.role == role && part.name == name) out.push_back(&part);
    collectParts(part.children, role, name, out);
  }
}

SemanticInfo infoOf(const SemanticPart & part) {
  SemanticInfo info;
  info.role = part.role;
  info.name = part.name;
  info.value = part.value;
  info.state = part.state;
  info.actions = part.actions;
  return info;
}

}  // namespace

Driver::Driver(Options options, ApplicationOptions application) : impl_(std::make_unique<Impl>()) {
  auto backend = std::make_unique<test::TestBackend>(options.rows, options.cols, options.display);
  impl_->backend = backend.get();
  app_ = Application::adopt(std::move(backend), std::move(application));
  app_->setClock(impl_->clock);
  // A script waits for the next frame of whichever loop is running, a modal's included.
  impl_->frame_hook = app_->backend().eventLoop().onFrame([this] {
    if (impl_->scripts.empty()) return;
    auto fn = std::move(impl_->scripts.front());
    impl_->scripts.pop_front();
    fn();
    if (!impl_->scripts.empty()) impl_->backend->requestFrame();
  });
}

Driver::~Driver() = default;

std::vector<Target> Driver::findAll(Role role, const Target * within) {
  std::vector<Target> out;
  Widget & root = app_->widgets();
  std::vector<int> path;
  Widget * start = &root;
  if (within) {
    start = resolvePath(root, within->path);
    if (!start) return out;
    path = within->path;
  }
  collect(*start, path, within, out, role);
  return out;
}

Target Driver::find(Role role, std::string_view name, const Target * within) {
  error_.clear();
  std::vector<Target> hits;
  for (Target & t : findAll(role, within)) if (t.name == name) hits.push_back(std::move(t));
  if (hits.size() == 1) return hits.front();
  error_ = hits.empty() ? "no control of that role is named \"" + std::string(name) + "\""
                        : std::to_string(hits.size()) + " controls of that role are named \"" + std::string(name) + "\"; give a scope";
  return {};
}

namespace {
// What a Target names: a widget of the tree or the dialog that has the input, both read the same way.
struct Subject {
  Widget * widget = nullptr;
  SemanticDialog * modal = nullptr;
  explicit operator bool() const { return widget || modal; }
  SemanticInfo semantics() const { return widget ? widget->semantics() : modal->semantics(); }
  std::vector<SemanticPart> parts() const { return widget ? widget->semanticParts() : modal->semanticParts(); }
  ActionResult performPart(const std::string & id, const ActionRequest & r) const {
    return widget ? widget->performPart(id, r) : modal->performPart(id, r);
  }
};

Subject subjectOf(Application & app, const Target & target) {
  if (target.modal) return Subject{nullptr, app.activeDialog()};
  return Subject{resolvePath(app.widgets(), target.path), nullptr};
}
}  // namespace

Target Driver::modal() {
  error_.clear();
  SemanticDialog * dialog = app_->activeDialog();
  if (!dialog) {
    error_ = "no dialog has the input";
    return {};
  }
  SemanticInfo info = dialog->semantics();
  if (info.role == Role::None) {
    error_ = "the dialog that has the input says nothing about itself";
    return {};
  }
  Target t;
  t.modal = true;
  t.role = info.role;
  t.name = info.name;
  return t;
}

std::vector<SemanticPart> Driver::parts(const Target & control) const {
  Subject widget = subjectOf(*app_, control);
  if (!widget) return {};
  if (!control.part.empty()) {
    // A part scopes its own children (a row's cells).
    std::vector<SemanticPart> all = widget.parts();
    const SemanticPart * part = findById(all, control.part);
    if (!part || part->role != control.role || part->name != control.name) return {};
    return part->children;
  }
  SemanticInfo info = widget.semantics();
  if (info.role != control.role || info.name != control.name) return {};
  return widget.parts();
}

Target Driver::findPart(const Target & control, Role role, std::string_view name) {
  error_.clear();
  std::vector<SemanticPart> all = parts(control);
  std::vector<const SemanticPart *> hits;
  collectParts(all, role, name, hits);
  if (hits.size() == 1) {
    Target t = control;
    t.part = hits.front()->id;
    t.role = role;
    t.name = std::string(name);
    return t;
  }
  error_ = hits.empty() ? "no part of that role is named \"" + std::string(name) + "\""
                        : std::to_string(hits.size()) + " parts of that role are named \"" + std::string(name) + "\"";
  return {};
}

SemanticInfo Driver::read(const Target & target) const {
  Subject widget = subjectOf(*app_, target);
  if (!widget) return {};
  if (!target.part.empty()) {
    // The control is still where it was; the part is looked up afresh by its id and must still be what it was.
    std::vector<SemanticPart> all = widget.parts();
    const SemanticPart * part = findById(all, target.part);
    if (!part || part->role != target.role || part->name != target.name) return {};
    return infoOf(*part);
  }
  SemanticInfo info = widget.semantics();
  if (info.role != target.role || info.name != target.name) return {};
  return info;
}

ActionResult Driver::act(const Target & target, Action action, Value argument) {
  Subject widget = subjectOf(*app_, target);
  if (!widget) return ActionResult::Unavailable;
  if (read(target).role == Role::None) return ActionResult::Unavailable;
  ActionResult result = !target.part.empty() ? widget.performPart(target.part, ActionRequest{action, std::move(argument)})
                        : widget.widget      ? widget.widget->perform(ActionRequest{action, std::move(argument)})
                                             : ActionResult::Unsupported;
  settle();
  return result;
}

void Driver::type(std::string_view text) {
  impl_->backend->pushText(std::string(text));
  settle();
}

void Driver::sendKeys(std::span<const Input> keys) {
  for (const Input & input : keys) impl_->backend->push(BackendEvent::makeInput(input));
  settle();
}

void Driver::key(int key, unsigned modifiers) {
  impl_->backend->pushKey(key, modifiers);
  settle();
}

void Driver::advance(std::chrono::milliseconds by) {
  impl_->clock->advance(by);
  impl_->backend->requestFrame();
  settle();
}

bool Driver::settle(int max_turns) { return app_->settle(max_turns) < max_turns; }

void Driver::nextTurn(std::function<void()> fn) {
  impl_->scripts.push_back(std::move(fn));
  impl_->backend->requestFrame();
}

std::string Driver::frameText() const { return impl_->backend->text(); }

void Driver::resize(int rows, int cols) {
  impl_->backend->resize(rows, cols);
  settle();
}

}  // namespace cellui::testing
