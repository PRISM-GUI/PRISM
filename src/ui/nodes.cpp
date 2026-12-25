#include <prism/ui/node.hpp>
#include <prism/ui/widget_node.hpp>

namespace prism::ui {

Node::Node() = default;
Node::~Node() = default;
Node::Node(const Node&) = default;
Node::Node(Node&&) noexcept = default;
Node& Node::operator=(const Node&) = default;
Node& Node::operator=(Node&&) noexcept = default;

WidgetNode::WidgetNode() = default;
WidgetNode::~WidgetNode() = default;
WidgetNode::WidgetNode(WidgetNode&&) noexcept = default;
WidgetNode& WidgetNode::operator=(WidgetNode&&) noexcept = default;

} // namespace prism::ui
