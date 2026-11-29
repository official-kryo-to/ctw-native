# Navigation captions

Original evidence was freshly read from the local ARM64 listing. Navigation metadata and geometry already come
from the user's extracted navigation tables and WAD; this change introduces no lookup data.

The native Game consumer queries the local player's navigation transition before physical integration, even in
a cutscene. It displays the resolved global GXT text only when the returned transition is true and cutscene is
false, then updates the miscellaneous text queue on the same frame. It never substitutes raw population labels.

The original player routine has no early return before its navigation call: vehicle watcher/collector work and
conditional flag/timer work precede Ped Process, then navigation lookup is unconditional. Dead, arrested and
network state add no admission guard. The returned transition, identity with the local player and cutscene byte
at 0x118A gate display. A transition consumed during a cutscene is not displayed later when that cutscene ends.

Original frame order: sequence Update, game-frame increment, event Process, overlay Update, process-manager
Process, other world managers, HUD UpdateText. The process manager invokes the player Process virtual method;
that calls Ped Process before the navigation consumer. Later Game Render invokes collision Process followed by
physical-integrator virtual slot0, whose target is physical integration, before PDA rendering. Thus caption
creation and its first timer decrement see the position after script callbacks and before physics. The native
misc update is separate from its existing early HUD update to preserve those dependencies without relocating
unrelated queues. This does not claim the entire native game scheduler is complete.

Player lookup uses coordinates at50/54, arithmetic-right-shift12 followed by signed divide5 truncating toward
zero. Its reserved cache entry at12+2*player is checked first, then recent slots in reverse order from next-1
(or7), wrapping through0 and stopping before next. Missing cache entries are skipped. A cache miss scans file
order with signed-short edges, strict minimum and inclusive maximum. It writes the selected index, including-1,
to the player's reserved slot without advancing the generic-query cursor. The index-change virtual callback
at18 resolves to the base RET for navigation, so there is no omitted notification.

Transition detection saves the old signed-short index before lookup. New -1 returns false; old -1 with a valid
new index returns true; otherwise ushort text IDs at metadata 0x28/stride 4 determine the transition. Geometry changes
sharing a text ID do not display a caption. Current-player text lookup repeats the player query and returns143
for no zone. The existing arbitrary-position lookup continues to return0 for no zone.

The typed miscellaneous string path checks TimeCycle byte1E12 first. ClearExtraColours confirms this is the
existing extra-colours flag; when enabled, it suppresses new requests without clearing old captions. Original
numeric dispatch chooses global strings for unsigned count>=ID and mission strings at ID-count-1 otherwise.
The current navigation consumer supplies resolved global strings; numeric mission fallback and generic script
heap counters remain outside this typed interface. Native ownership replaces borrowed string and pool storage.

Screen coordinates retain uint32 arithmetic: ((width+(width<<1))<<8)/height, with height 0 replaced by 1; subtract
1024, use subtraction 1023 for a negative result, arithmetic-right-shift 1, subtract from 20 with wrapping arithmetic.
The miscellaneous display adapter checks extra colours, allocates the ScriptText, queries width once, then height
once and again if nonzero; an initial zero supplies divisor 1. Its private initialization helper receives this
effective divisor. A zero second result
preserves ARM UDIV's zero result. Init truncates X/Y to signed16, duration 100 to ushort, font 5 to byte, with Y 720, flashing false,
centred false and default wrap width 1016. It does not change global font scale and uses ordinary projection 8.

Add(true) removes the previous head's sprite, retains its queue node, prepends and prints the new head. Queue
Update decrements every node's ushort timer unless paused. It removes a node only if total!=0 and remaining==0,
then prints its successor before continuing; that successor is decremented on the same pass. Total 0 is unlimited
and its remaining timer wraps. Existing ScriptText destruction removes its retained render sprite.

After dynamic layout, the original miscellaneous update reads camera float1090 and signed direction byte108D.
Amount>0 and direction>=0 hides the head and its shadow and skips the entire queue update, freezing all timers.
Otherwise it resets head sprite offset to 0, shows it and updates the queue with paused. Native misc sprites retain
zero offsets and have no producer assigning another value; this leaves text position unchanged. Negative direction
shows and ages captions immediately while bars are moving out. Extra colours and cutscene do not replace this
visibility gate. ClearAllPrintTexts continues to clear only the independent information queue.

Not ported: the remaining dialog/reason/mission-name queue layout, mission-name fading and script help-input flags
in the full HUD update (the corresponding native queues and script flags are absent). Existing unsupported
generic ScriptText flashing/callback forms are unchanged; this nonflashing navigation consumer does not use them.
