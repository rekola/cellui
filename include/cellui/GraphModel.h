#pragma once

#include <cellui/Color.h>
#include <cellui/GraphTopology.h>
#include <cellui/StyleProvider.h>
#include <cellui/TextStyle.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cellui {

// What a Graph shows. Asked on the UI thread. The graph never copies it and asks for a label only when it is about to
// write it, so a model of a million nodes makes no million strings.
class GraphModel {
 public:
  // A colour: a fixed one, or a role of the theme read at each redraw (&StyleProvider::emphasis_color).
  using Paint = std::variant<Color, Color StyleProvider::*>;

  virtual ~GraphModel() = default;
  // Never null. The same pointer means the same graph: the layout is kept (Graph::modelChanged()).
  virtual std::shared_ptr<const GraphTopology> topology() const = 0;
  virtual std::string label(uint32_t node) const = 0;
  // Parts of the label with a colour or a face of their own, as byte ranges of label(): asked for as the label is drawn. The colours
  // give way to the marking of the cursor's label in a focused graph and of one held down. It must not change the label's width (no bold).
  virtual TextEmphasis labelEmphasis(uint32_t /*node*/) const { return {}; }
  // A number that names the node's item and stays the same while the item is in the model, whatever its index: a model
  // whose topology changes gives one to every node, and each item keeps its place and the cursor stays on its own. Unset
  // (the default) is no identity: a new topology is laid out from nothing and has no cursor.
  virtual std::optional<uint64_t> nodeKey(uint32_t /*node*/) const { return std::nullopt; }
  // Each node's colour, as an index into palette(). An immutable array, which a drawing thread could read. Null, or an index
  // the palette does not have, is the text's colour.
  virtual std::shared_ptr<const std::vector<uint8_t>> nodeColors() const { return nullptr; }
  virtual std::vector<Paint> palette() const { return {}; }
};

}  // namespace cellui
