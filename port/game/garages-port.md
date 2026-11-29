# Physical garage audit

Evidence: the supported ARM64 listing and raw `libGame.so` bytes, read with
`scripts/re/trace.py` and `GameBinary.read`. This inventory distinguishes the
physical `cGarageManager` from the script `GarageManager`.

* Physical manager initialization reads `garages.dat` as 16-byte records. Native
  `load` parses signed XYZ, signed heading and unsigned model. Reset clears the
  native records and placement associations. Not ported: original fixed-capacity
  allocation, area object pool/destruction and weak-proxy allocation (the native
  backend owns vectors and cached collision placements instead).
* Adding a garage calls `fastsin(heading)` and `fastsin(heading+0x4000)` without
  narrowing the second argument. Signed 64-bit multiplication by `0x999900000`,
  high-word extraction, the `12/20` front dimensions, inside `0x1800/0x1000`
  products, absolute values, arithmetic halves, inside Z offsets `0x800+0x800`,
  base-Z logical shift 12 and short stores map to `load(bytes)`. Front and inside
  area centers/half dimensions are stored separately. Original rectangular-area
  setup adds half-height to its input center; its getter returns that center.
  Not ported: generic virtual area allocation (only these rectangular areas are
  needed here). Initial state is 2, height 0.
* Nearest physical garage calls the front area's center getter, wraps each
  subtraction to 32 bits, sums signed squares modulo 64 bits, converts the
  unsigned sum to double, takes square root and truncates to unsigned 32 bits.
  Selection uses signed strict less-than with initial `0x7A120000`; ties retain
  the first record and a nonempty list falls back to index 0. Not ported: the
  original invalid zero-count dereference (native returns -1 at this boundary).
* Door association compares the model and the signed wrapped expression
  `(door.x+door.y)-(front.x+front.y) <= 0xFFF`, with no absolute value or lower
  bound. It chooses the first match, assigns the door and disables collision.
  Not ported: generic weak-proxy ownership (the loaded-placement association
  records replacement and invalidation in the native streaming backend).
* Open stores state 3 then disables the linked door's collision immediately.
  Close only stores state 1. WhenOpen retains the supplied callback. Native
  callbacks use `std::function`; not ported: invalid weak proxy dispatch and
  script member-function ID masking `0x3FFFFFFF` (no such native handles exist).
* Processing first copies the linked prop's XY and sets its Z through the
  original virtual position call, sign-extending the short sum of height and
  base-Z shifted 12. States 1/2/3 enable collision; state 0 disables it. States
  1/3 emit event `0x58`, volume `0x7F`, frequency `0x5DC`, original entity audio
  ID, priority -1, count 1, zero local offset and false flag. Native object audio
  uses a stable per-garage owner and world position. Not ported: original audio
  entity registration, priority and entity lifetime (the existing sound backend
  owns playback). Closing tests signed height >=1, subtracts `0x333` from its
  unsigned low halfword and branches on unsigned result >0. Otherwise it stores
  height 0/state 2 and enables the linked collision. Opening tests signed height
  <`0x3000`, stores short height+`0x333` and returns if old height <`0x2CCD`;
  otherwise it invokes the retained callback, then overwrites state 0/height
  `0x3000`. Tests cover both one-frame collision delays, underflow and reentrancy.
* The garage-specific spawn path overrides model collision. Raw box XY at
  `0x47C708`, immediate Z `0x5000` and offset `(0, rawY, rawZ)` at `0x479AC0`
  map to the dedicated runtime box. Primitive setup halves signed dimensions,
  masks a negative Y half to 16 bits and uses Z half `0x2800`. Offset products
  shift separately by 12, then add with 32-bit wrap; heading uses quantized
  sine/cosine and the entity's matrix signs. Rendering uses the same matrix.
  Not ported: generic primitive type byte, bounding radius virtual setter and
  center-of-gravity `(0,0,0x2800)` (native box queries use dimensions directly);
  dynamic-prop pool allocation, physical-property locking and static-physical
  list insertion (native runtime shapes are already immovable). The dedicated
  geometry is never replaced with model geometry when extraction is missing.
* `garage_tables.bin` has magic `CTWGAR01`, raw box XY, raw offset YZ, then the
  27 position/type descriptors from the script manager's initialization. Both
  extractors read the same addresses; byte parity is checked against the binary.
  Script manager initialization, storage handlers and vehicle-preserver callbacks
  are separate dependencies, not claimed as physical garage behavior.

Native integration visits already-loaded kind-1 placements without loading new
cells, replaces their static shapes, moves the current linked door and removes
its collider when streamed out. Not ported: original sector spawn ordering and
shared dynamic-prop destruction callbacks (the native streamer has neither).
`--ui FRAME:garage=ID,1` opens and `...,0` closes a physical garage for headless
verification; this does not implement the script garage handler.
