# Retained script callback validity

Evidence: the supported ARM64 listing, freshly traced for script process Stop,
Call, SetState, OnEvent, destruction, callback construction/destruction and weak
proxy Set/Release. Safehouse Cleanup and the door completion consumer were also
traced. The native implementation supplies callback validity; it does not claim
complete generic script-process or event-manager implementations.

The original callback stores a weak target proxy and the low 30 bits of an event
ID. Dispatch loads the proxy's payload and skips a null target. A live target's
virtual slot +10 invokes OnEvent with the masked ID. The script process resolves
that ID in its member-function table, adjusts `this`, and directly or virtually
calls the selected member. Native closures retain a weak generation token and a
typed function; they check expiration before calling it. The callback does not
retain the script object, consume itself or change validity when copied.

Stop first detaches and dispatches an optional stop-handler (+28/+30). It then
clears its general proxy's target, allocates a fresh 0x10-byte proxy, stores the
current target, assigns that proxy and clears the member-function table's count
at +3A. SetState performs the same invalidation, calls virtual +58, then invokes
its requested direct/virtual state member. The base +58 target is a no-op;
derived implementations can override it. Native `invalidate` expires the old
token before creating a new one, so previous copies stop dispatching while new
bindings remain usable. Existing `ScriptProcess::stop` and mission cancellation
also discard local waits/watches and invalidate callbacks already copied out of
those queues. Their existing generation checks stop the remainder of a due
batch when a running callback cancels it.

Call searches the original two-word member-function entries, reuses a matching
entry or appends one, then returns the current weak proxy and masked table ID.
Callback construction selects the target proxy or the null proxy and maintains
its reference count; destruction releases it. Proxy Set detects identical
proxies and otherwise increments the new reference count and releases the old
one; the pool frees an unreferenced proxy. Script destruction unlinks listener
links +10/+18 and clears its proxy payload before releasing it. Native shared
and weak control blocks own this memory; owner destruction expires the token.

Not ported: generic member-function interning, persistent-callback flags,
optional stop handlers, derived default-callback hooks and script event-manager
registration (the native script interfaces do not expose those protocols).
Native typed closures implement the supported dispatch targets without the
original ARM member-function encoding, pool or numerical ID table.

The real retained caller is safehouse entry: the parent binds its DoSave
continuation, the child door independently retains it, and parent Cleanup must
invalidate it before its purchasing/control boundary. Cleanup's first operation
is Stop even when the subsequent +295 guard prevents object teardown. Native
safehouse callback cancellation therefore expires the retained door continuation
before the busy-save boundary, and cancels its own countdowns. DoSave also stops
both parent callbacks and the child door's waits before starting the next stage.
The legacy walk-out completion is guarded by the same owner.

An expired guarded `std::function` is still nonempty. Existing consumers use that
presence test only to attempt dispatch; the guarded no-op has the same effect
as the original null-proxy branch. This adapter is not a general callback-validity
query. An absent function instead binds to an empty `std::function`.

Not ported: the busy safehouse save/control teardown, full PDA save handoff and
the independent walk-out camera/entity-cleanup dependencies (those native
interfaces remain incomplete). Callback validity does not supply their results.
The physical garage has no gameplay caller installing an opening callback yet;
its future script caller must bind the callback to its actual owner's token.
