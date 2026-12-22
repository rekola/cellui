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

SemanticInfo Driver::read(const Target & target) const {
  Widget * widget = resolvePath(app_->widgets(), target.path);
  if (!widget) return {};
  SemanticInfo info = widget->semantics();
  if (info.role != target.role || info.name != target.name) return {};
  return info;
}

ActionResult Driver::act(const Target & target, Action action, Value argument) {
  Widget * widget = resolvePath(app_->widgets(), target.path);
  if (!widget) return ActionResult::Unavailable;
  SemanticInfo info = widget->semantics();
  if (info.role != target.role || info.name != target.name) return ActionResult::Unavailable;
  ActionResult result = widget->perform(ActionRequest{action, std::move(argument)});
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
