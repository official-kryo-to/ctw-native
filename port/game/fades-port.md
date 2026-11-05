# Screen fade audit

The original cScreenFade interpolation is separate from Camera's callback timers. The old native object mixed
the two, exposed no white/partial/automatic-return commands, and converted its normalized alpha back to a byte
with a different rounding result. Both player fade states now exist; only the first is drawn by the Android
game, while the second still processes its own interpolation.

| Original routine | Calls, branches, fields and constants mapped to the native object |
| --- | --- |
| FadeIn | No calls. W2 low bit selects mode +14=0xFF/0xBF; W3 low bit optionally writes level +8=0x10000. Target byte +16=0; wrapping negation of level; signed division by max(frames,1); zero quotient uses the full negative remainder. Store step +C. Return duration +4 and auxiliary phase byte +0 are not cleared. Native in preserves all of these operations. |
| FadeOut | No calls. Read level +8; mode +14 from W2 low bit; target +16=16. Word subtraction 0x10000-level, signed divide by max(frames,1), use remainder if quotient is zero; store step +C. W3 low bit stores the original frames argument to +4, otherwise leaves +4 untouched. Native toBlack supports both black/white modes and optional return. |
| Fade | No calls. Compute target word LSL12 minus level in 32 bits, divide by max(frames,1), full remainder if quotient zero. Store only the low byte of target at +16, then the step +C. The step calculation uses the original target word before truncation. Native fade preserves this ordering. |
| Process | No calls. Step +C==0 -> event0. Otherwise add step to level with word wrapping; compare signed (level>>12) against unsigned target byte. Positive step: reach/pass target or signed (targetFixed-step)<level -> clamp level, clear step/phase, event3. Nonzero return duration +4 additionally selects target0, clears +4, selects modeFF, and creates a negative return step using unsigned division by max(signed duration,1), with full targetFixed when denominator>targetFixed. Negative step: signed (level>>12)<=target or level<signed(targetFixed+step) -> clamp/clear step/phase, event2. Otherwise event1, retain step. Native tick now returns these events and preserves all word operations and comparisons. |
| Reset | No calls. Clear phase byte +0 and target byte +16; write level10000 and stepFFFF0000 as the original paired word store; mode +14=FF. Leave +4 and +10 unchanged. Native reset keeps the automatic-return duration and blend state. |
| Clear | Original instruction is RET. Native clear intentionally has no effect. |
| IsFading | Step +C nonzero or auxiliary byte +0 nonzero ->true, otherwise false. Native fading includes both fields. |
| SetBlendAlpha | No calls. OR the four argument words with LSL0/8/16/24, force bit6, store word +10; no per-component byte masks. Native setBlendAlpha preserves this packing. |
| Render, colour portion | Read level +8 ASR8; below1 draws nothing; signed min255 and clear negative result. Mode +14 contains both bits0xC0 -> black RGB, otherwise white. Alpha is the quantized byte. Native renderColour supplies this exact RGBA value to the existing fullscreen HUD rectangle. A half fade has alpha128, not127. |

Not ported: Render's PDA-scissor flag at +17D8, PDA OrthoAdjust/OrthoRestore and exact cGlVtx2dP submission
(the native single-screen HUD backend draws the fullscreen rectangle). The constructor's immediate Render,
player-id +18 and secondary flag +17 are also not claimed ported; native Game construction precedes its GL
context and retains its existing clear initialization. Reset is available separately with its original state.

Camera FadeIn's callback overload schedules Timer.Wait(frames+1) even when interpolation already ended or had
no distance to cover. It must not be replaced with a cScreenFade completion callback; the native fade object
no longer offers that invented coupling. Existing KEN_A01 helpers already keep this timer separately. The
safehouse continuation still needs its caller state machine updated to use the two fade states and original
timers; this dependency change is committed first so its arithmetic can be tested independently.

Synthetic regressions cover black/white byte quantization, every process event, automatic return and its mode
change, early fade-in completion, partial and narrowed targets, Reset's retained fields, Clear, IsFading,
zero/large durations, blend packing and signed word overflow without C++ undefined arithmetic.
