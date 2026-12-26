"""An order from new to delivered; what does not fit is refused."""
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
from state_machine import StateMachine  # noqa: E402

TABLE = {("new", "pay"): "paid", ("new", "cancel"): "cancelled", ("paid", "send"): "sent", ("sent", "arrive"): "delivered"}
order = StateMachine("new", TABLE, listener=lambda old, event, new: print(f"  {old} -> {new}"))
for event in ("send", "pay", "cancel", "send", "arrive"):
    print(f"{event}:", "moves" if order.can(event) else "refused")
    order.fire(event)
print("the order is", order.state())
