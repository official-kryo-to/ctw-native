# Script info text and safehouse zone projection

Evidence was freshly read from the ARM64 listing for HUD PrintText wrappers,
ClearAllPrintTexts, UpdateText, script-text construction/initialization/printing/
destruction, queue insertion/update/clear, the zone projection wrapper and its
matrix/scale dependencies. The local ledger records every direct call and
constant in these routines. This does not claim the whole generic HUD runtime.

## Text and queue inventory

| Original routine | Calls, fields, branches and native mapping |
| --- | --- |
| HUDImpl numeric PrintText | Tail-forward its ID, coordinates, font, duration, flash flag and wrap width to HUDText. The native caller resolves its supported global navigation key through the existing global GXT reader and calls a typed text interface. Generic numeric mission-text fallback remains outside that interface. |
| HUDText numeric PrintText | Unsigned global-string-count comparison selects GlobalText, otherwise MissionText with wrapping ID-count-1; GetString then forwards to the string overload, with copy flag false. The typed native interface receives its already-resolved text. It does not manufacture a missing mission string. |
| HUDText string PrintText | Increment ScriptTextAlloced, allocate0x58 from current script-text allocator through vtable0, construct object. If valid, store low16 wrap at38; Init(copy flag, text, x,y,duration,font,false,flash). Queue empty skips the explicit Print; nonempty prints the new entry immediately. Add(false) then appends it, or prints it itself when empty. Native typed strings/unique_ptr own the object, and info_ performs this same printing/insertion order. Therefore info texts are concurrent, unlike a queue that only shows its head. Shared script-heap accounting/exhaustion and generic flashing remain absent. |
| ScriptText construction | Create weak target/proxy, zero node links10/18, text20, sprite28, coordinate/timer words30..36; initialize wrap38=1016, bytes3A..3E=0; initialize optional callback40/48 to null. Native member initialization and typed ownership replace ABI list/weak storage. No callback producer is exposed by this typed interface. |
| ScriptText Init | Free a previously copied text when type3D==1 and pointer20 nonnull. Copy flag copies Unicode length+terminator into current heap; otherwise borrow. Store low16 duration twice at34/36, text20, ownership3D, low16 x/y30/32, low8 font3C, flash low bit3B. Nonnull text calls TextSize with input wrap38, low8 font, first0,maxFFFF, stores low16 width38 and height byte3A. Null text zeros both dimensions. Store final centred low bit3E. Native std::u16string owns its text; timers/coordinates/font retain these truncations, and the existing FontManager computes dimensions when game fonts are loaded. This change corrects the previous unmasked native font assignment. |
| ScriptText Print | Reject ownership state>1, null text, or an existing sprite28. Optional centre3E sets font justification4000. AddSpriteImpl uses text20,font byte3C,signed x/y shorts30/32, screen restriction0, style10, width ushort38, default justification, first0,maxFFFF, null links, and projection8 or zones-hack20. It stores sprite28, sets flashing, speed10, style0 and alpha-modifiable false, then restores justification0 when centred. Native ordinary and zone-text interfaces only supply nonflashing entries. Their captured per-entry projection reproduces the original global flag at immediate insertion/Print; existing rendering supplies alpha1 rather than a modifiable global HUD alpha. |
| ScriptText destruction | Remove a nonnull sprite and set28=null; free an owned text buffer; release optional weak callback; unlink existing node links; null the weak target payload and release it. Native destructor now removes its retained sprite before unique_ptr/string cleanup. This prevents the render list from retaining text after native owner destruction. Generic original weak-ID handles and custom heap accounting are outside this interface. |
| Queue Add | Empty or showNow removes the old head's valid sprite, inserts the new node at the head and Prints it. Otherwise append at the tail. Native list/unique_ptr represent the links. The info string wrapper explicitly Prints before nonempty append, as above. |
| Queue Update | Iterate every linked node, not just the head. Unless paused, decrement low16 remaining34 with wrapping. If total36!=0 and remaining34==0, unlink/delete it and Print its successor unless the sentinel was reached, then continue. Native update preserves this order. Queued info texts independently age; duration0 remains persistent while its remaining field wraps. |
| Queue Clear / ClearAllPrintTexts | Clear repeatedly destroys linked objects and empties the list; the wrapper operates only on m_InfoTextQueue. Native clearAllPrintTexts clears info_, leaving objective/help/win-lose/busted-wasted queues intact. |
| UpdateText | Original queue order is dialog, win/lose, reason, busted/wasted, mission name, info; then dialog positioning, mission-name fade, dynamic layout, misc visibility/update and help input flags. Native supported win/lose and busted/wasted queues now precede info_, and info_ precedes dynamic layout. Other queues, their placement/fades, generic app visibility and script help-input flag publication remain absent. |

The original queue Update/Clear vtable8 deletion target is the deleting
script-text destructor: it invokes destruction, decrements ScriptTextAlloced and
frees through the current heap. The allocation vtable0 target is the current
script-text memory manager's Allocate. Native ownership supplies the supported
object/sprite/string lifetime without introducing a script-heap success result.

## Zone projection and scoped scale

The visible safehouse producer is normal Save entry, not the legacy walk-out
start. Original SaveWalkOut prints a zone and immediately invokes SaveFinished,
which clears the same info queue before another rendered frame; treating that
print as a long visible walk-out caption would invent behavior.

Normal Save sets phone/tablet text scale, enables zones-hack, prints its zone,
disables the flag and restores scale1 before starting the entry door. DoSave
later clears info text. The typed printZoneText adapter captures projection20
for its immediately printed entry, uses the caller's actual profile scale for
TextSize and glyph construction, then restores1. The current native caller
uses its supported phone profile1.5; hardware tablet/form selection remains
unported rather than a fabricated IsAPhone result.

| Original projection dependency | Native mapping and inventory |
| --- | --- |
| OrthoAdjust | Zero mode returns. Otherwise projection MatrixMode, PushMatrix, then OrthoCorrectionBeforeRender(mode,offset0). Native RenderSprites already pushes the projection/modelview matrices and restores them after the sprite pass. |
| OrthoCorrectionBeforeRender | Optional notch corrections for bits11+0/1; select projection and identity; priority dispatch is bits1,0,2,3,9,5,6,7,8,10,4. New mode20 covers bit5 with zero app offset. Its independent cached matrix computes only before first use; nonzero app offset would invalidate it for the next pass, but that generic app-offset path is absent from the typed HUD caller. Ordinary existing HUD modes remain in place. Notch offsets, other app projections and nonzero generic app offsets remain outside the native HUD interface. |
| Mode20 | Unsigned screen width -> float, subtract zero offset, multiply by scalar1/1024; call CalcOrthoMatrix(scale,0,0); store cache valid; load the matrix and restore modelview selection. Native caches the same zero-offset mode on first render use. |
| CalcOrthoMatrix | Build translation(-512,-384,0), scale(s,(768/height)*s,1), translation(512,384,0). Multiply first two, then the third. Build orthographic bounds from float width: offset=(width-1024)*0.5, left=-offset,right=offset+1024,bottom0,top768,near0,far1. Multiply the composed affine transform by that projection. Native uses the same sequence of single-precision operations and matrix products. Screen dimensions come from the actual render caller. |
| Raw scalar constants | GameBinary reads confirm shared scalar pairs at479648=(-384,0),479A30=(1,0),47A2B0=(384,0). These initialize ordinary affine matrices, not game lookup data. Immediate bit patterns confirm512,768,1024 and1/1024. No extracted gameplay table or binary bytes are embedded. |
| MatrixMultiply4x4float | For each of four rows and three columns, multiply a[row+1]*b[4+col], fused-add a[row]*b[col], fused-add a[row+2]*b[8+col]; final row additionally adds b[12+col]. Store final column0,0,0,1. Native uses fmaf in this exact order, including the final nonfused translation add. |
| emu_glOrthof | Compute float dx=right-left,dy=top-bottom,dz=far-near; scale2/dx,2/dy,-2/dz and translation -(left+right)/dx,-(bottom+top)/dy,-(near+far)/dz, final1. The projection stack was set to identity before this operation, so its matrix is represented directly in the native product. |
| SetPhoneTextScale / Restore | Original returns the old scale, queries IsAPhone and stores the selected second/first input. Original Save ignores the return and later stores1 through RestorePhoneTextScale. Native adapter accepts the supported caller profile's scale and performs the same scoped storage/restore without a fake hardware-form query. |

The normal safehouse caller's screen-ratio comparisons, actual navigation text
lookup, coordinates and DoSave clearing are integrated separately in safehouse
code. The info queue is not justified by a synthetic-only producer.

Synthetic checks can inspect typed info entries without game assets: low16
coordinate/duration and low8 font storage, paused versus running timers,
independent expiration of multiple entries, preservation of other queues during
clear, per-entry zone projection and restoration of global text scale. A sprite
created from synthetic image metadata also proves that ScriptText destruction
unlinks a retained render-list entry. Projection checks use the same helper that
the real renderer loads; visual validation must inspect the actual normal-save
caption in a headless game run.

## Deleting only the current objective

Save's existing ClearAllPrintTexts call is followed by DeleteCurrentObjective
before changing marker style or starting the cutscene. This is independent of
clearing the info queue and does not clear the objective queue as a whole.

The HUDImpl wrapper tail-calls HUDText. HUDText reads the objective's current
pointer at40. If present, it writes remaining frames0C=1 and returns, regardless
of the string's MarkForNotClear flag; it does not clear that flag or delete the
object during this call. Otherwise its virtual slot28 plucks one queued head.
The actual primary cObjectiveText vtable resolves that slot to PluckQueueHead:
an empty/sentinel queue or collapsing byte3C returns null; otherwise unlink the
head's doubly linked node, decrement count28 and return its string. The wrapper
then frees its optional character buffer and the string. Native
deleteCurrentObjective follows the same branches using current()->frames=1 or
the existing empty/collapsing-guarded dropHead, whose owned string/node teardown
uses RAII. It preserves every later queued objective and ignores keep flags.
