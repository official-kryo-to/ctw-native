# Interior area-callback publication order

Freshly read interior Init, DoSetup, SetDefaultCallBacks, DoorToggle, SwapToggle,
AnimateDoors; entity area callback construction/update; listener AddAreaCheck and
OnEntityMoved; script Call/Stop; callback-list Add/assignment/ProcessList; queued
Event and EventManager.Process. This is a narrow ordering correction inside the
existing native polling model, not a complete shared event runtime or handler.

The callback setup registers area watches in this order for each valid door:

| Inside state | First | Second | Third |
| --- | --- | --- | --- |
| Outside | Front fully inside4 -> DoorToggle | Front fully outside16 -> DoorToggle | Rear enter1 -> SwapToggle |
| Inside | Rear enter1 -> DoorToggle | Rear fully outside16 -> DoorToggle | Front enter1 -> SwapToggle |

Before those area watches it also registers enter-vehicle -> DoorToggle. A
separate leave-vicinity cleanup watcher follows after all doors, then AnimateDoors
runs immediately. Those vehicle/vicinity protocols are separate listener lists;
this patch changes only the order of the native area-watch list.

Original AddAreaCheck copies the current listener area-head index from4C into
the new callback's next byte10, then replaces the listener head with the new
callback's pool-index-plus-one. This is prepend, not append. OnEntityMoved loads
that head and calls Update on each node before following its next10. Invalid
callbacks are unlinked and their weak reference/list/pool storage released.
Thus the original area watcher publication order is exactly reverse registration
order, across doors as well as within each door.

Callback construction sets next10=0 and action12. For full-outside actions30 it
initializes previous-state11 through position vtable30, for full-inside actionsC
through vtable28, and for enter/leave3 through vtable38 with scale1000. The native
watch constructor already captures those current predicates, so no initial edge
is manufactured by this change. Rectangle type1 predicates ignore height;
full-inside contracts both half-extents by2000, full-outside expands by2000 and
is true only beyond those inclusive expanded limits.

Update first prunes invalid callback entries without dispatch and checks the
position's weak target. The relevant actions1/4/16 publish an event only when
their predicate becomes true after previously being false, then store previous
state1; the inverse edge clears previous state without publishing. Their actual
virtual targets are sAreaPrimitive.IsInArea(+38), IsFullyInArea(+28), and
IsFullyOutOfArea(+30). Publication copies the callback list into the event ring;
it does not invoke the handler immediately.

The ordinary script Call function produces a masked low30-bit member-table ID,
so these interior callback lists have priority0. Callback-list Add stores the
ID's upper2 bits as list priority; assignment copies live entries and restores
the original list priority. EventManager.Process snapshots queued ring entries,
sorts descending priority with its original nested swaps, dispatches and clears
every snapshot list, and repeats until no newly queued list remains. Only then
does it process timer events. When all competing lists have the same priority,
the sorting performs no swaps, retaining publication order. Other priorities
can indirectly reorder equal-priority lists, which is why this patch does not
claim the full original shared-priority result.

Each dispatched callback list checks its weak target again before invoking the
event handler. Script Stop clears the old target, creates a new proxy and clears
the member-function table count. SwapToggle starts with Stop; DoorToggle finishes
by SetDefaultCallBacks, which starts with Stop. Therefore the first valid
interior edge invalidates other callbacks in that old generation. Native both
handlers similarly clear/reinstall watches; returning immediately after the
first edge drops their obsolete remaining checks. Updating the other old watches'
previous-state bytes first would have no observable surviving effect because
that generation is discarded. With no firing edge, reverse traversal updates
all watch states as before.

Concrete isolated tie regression: initialize an unlocked one-door interior with
the player already at the front area's centre and animation state0, then move
directly to the rear centre before the next handler tick. Front-full-outside and
rear-enter both become true. Original head-first publication puts rear-enter
SwapToggle before front-outside DoorToggle. SwapToggle enters the interior,
sets its building swap/extra colours and invalidates the old DoorToggle. Native
forward iteration instead fires DoorToggle first, reinstalls rear-enter with
previous=true, and can permanently lose the interior swap until leaving and
reentering the rear area. Reverse traversal corrects that winning edge.

The no-data regression in InteriorTestAccess uses its existing synthetic table,
DoorInfo count1/model60/travelZ5000, player at pairs5 (front centre), Init group8.
It then puts the player at pairs6 (rear centre), ticks, and asserts inside=true,
world swap8=1, extraColours=true, and door animation state remains0. It starts
without an active animation timer and uses a fresh Game fixture to avoid
another handler sharing the same marker/runtime-shape owners. The second
crossing back to the front asserts restored group8/weather and the symmetric
inside registration order. These are renderer-consumed swap/colour states.

The raw original front/back offsets were reread from binary47AF08/4802D8 to
confirm disjoint area placement. No original bytes are added by this patch;
tests use synthetic input. Normal small walking steps often separate these
edges, while script/mod relocation can trigger the tie. Current native input
and scripting paths already expose such relocation, so the difference is
reachable without inventing geometry or callback results.

Not ported as shared infrastructure: queued publication at the original world
movement phase; global ring capacity32 and timed capacity128; cross-handler
priorities and their unstable equal-priority effects; event-before-timer phase;
typed vehicle listener events; dynamic-prop pool/weak-list allocation. Native
tick still advances an active animation timer before polling its local watches
and handles its vehicle check separately. Changing those phases in this local
patch would be an unsupported scheduler approximation. The patch adds the
explicit boundary to source and claims only correct area-list traversal order.
