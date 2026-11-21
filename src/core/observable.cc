#include "mooncake_ui/core/observable.h"

namespace mcui::core {

ObserverNode::ObserverNode(NotifyCallback callback, void* user_data)
    : callback_(callback), user_data_(user_data) {}

ObserverNode::~ObserverNode() { Detach(); }

void ObserverNode::SetCallback(NotifyCallback callback, void* user_data) {
  callback_ = callback;
  user_data_ = user_data;
}

void ObserverNode::Detach() {
  if (owner_ != nullptr) {
    owner_->Unsubscribe(*this);
  }
}

bool ObserverNode::Attached() const { return owner_ != nullptr; }

ObservableBase::~ObservableBase() {
  for (auto* cursor = cursor_; cursor != nullptr; cursor = cursor->previous) {
    cursor->owner = nullptr;
    cursor->next = nullptr;
  }
  cursor_ = nullptr;
  while (head_ != nullptr) {
    Unsubscribe(*head_);
  }
}

void ObservableBase::Subscribe(ObserverNode& node) {
  node.Detach();
  node.owner_ = this;
  node.next_ = head_;
  if (head_ != nullptr) {
    head_->prev_ = &node;
  }
  head_ = &node;
  ++count_;
}

void ObservableBase::Unsubscribe(ObserverNode& node) {
  if (node.owner_ != this) {
    return;
  }
  for (auto* cursor = cursor_; cursor != nullptr; cursor = cursor->previous) {
    if (cursor->next == &node) {
      cursor->next = node.next_;
    }
  }
  if (node.prev_ != nullptr) {
    node.prev_->next_ = node.next_;
  } else {
    head_ = node.next_;
  }
  if (node.next_ != nullptr) {
    node.next_->prev_ = node.prev_;
  }
  node.owner_ = nullptr;
  node.prev_ = nullptr;
  node.next_ = nullptr;
  --count_;
}

std::size_t ObservableBase::ObserverCount() const { return count_; }

void ObservableBase::NotifyAll() {
  NotificationCursor cursor{this, head_, cursor_};
  cursor_ = &cursor;
  while (cursor.next != nullptr) {
    ObserverNode* node = cursor.next;
    cursor.next = node->next_;
    if (node->callback_ != nullptr) {
      node->callback_(node->user_data_);
    }
  }
  if (cursor.owner != nullptr) {
    cursor.owner->cursor_ = cursor.previous;
  }
}

}
