// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

class Game;
class RoadNetwork;

// The GPS's route over the road network (cGPS::CalculateRoute) and what it is built from:
//
// cAStarEngine with a cAStarNodeRepository of 850 nodes (cGPS +0x360): a node is {cNodeId, u16 parent, u16 next,
// u16 cost so far, u16 estimate}; node 0 heads the free list (next = (i + 1) % 850 at the start). The open and closed
// lists are 10 chains each, by the node id's low half modulo 10. Update takes the fittest open node (the least cost +
// estimate, the first found on a tie), stops at the goal (it goes back on the open list), and otherwise asks the path
// control for its children: one already open or closed is replaced when the new way there is cheaper (the closed one
// reopened), else a new open node gets its estimate. Running out of nodes ends it with status 3, an empty open list
// with status 2. The path is read back from the goal through the parents.
//
// cGPSNodePathControl: a link costs its 2D length in whole units; the estimate is the 2D distance to the goal scaled
// by the turn into it (0.5 straight on, 1.5 doubling back). cGPSNodeManhattenPathControl (the second try): the same
// cost, the estimate |dx| + |dy| in whole units, and no nodes in use (their flags' low bits) unless the request
// allows them.
//
// cWorldNodeData::GetClosestNode, for the GPS's constraints (cPositionConstraints::Reset(0), then +0 = 2 and +0xB =
// 1: nodes on land, z >= -2, restricted roads allowed): within 25 units the local area's road links first
// (cLocalAreaKnowledge::GetNearestNodePosition) when there is no direction to keep to; then every link of the global
// nodes listed by the sector at the position (all of them where it lists none, or `far`) within 300 units (4000 when
// `far`) on both axes: the point on it nearest the position, the least by the larger of |dx| and |dy|; with a
// direction, only links whose far end lies ahead; with a minimum, only points farther than it.
//
// The port has the global road nodes only (cNodeId type 0), so a node id is its index.
namespace Gps {

constexpr uint32_t kInvalid = 0x30000;   // a cNodeId of type 3

struct ClosestNode { int a = -1, b = -1; int32_t t = 0; int32_t point[3] = {0, 0, 0}; int32_t dist = 0; };

// cTarget as a link (SetLink): from a towards b, `ratio` (+0x18) of the way in ten-thousandths; `second` (+0x1E bit
// 9) when the link's metadata is b's
struct Target {
    bool linked = false;
    int a = -1, b = -1;
    int16_t ratio = 0;
    bool second = false;
    void setLink(const RoadNetwork& rn, int a, int b, int32_t t);   // SetLink(a, b, t, 0x1000)
    void worldPos(const RoadNetwork& rn, int32_t out[3]) const;    // GetWorldPos (no lane offset)
};

// cGPS::CalculateRoute: the nodes from the start's link to the destination's (at most 100); `direct` (cGPS +0xB08)
// when both lie on the same link (the route is drawn straight between them); `destPoint` (+0xAE8) is the
// destination's point on its link. It sets the start and destination targets as it goes (once the destination has
// a road), so they can change even when it fails; `count` is only written on success.
struct RouteResult { std::vector<uint32_t> nodes; bool direct = false; bool linked = false; Target start, dest;
                     int32_t destPoint[3] = {0, 0, 0}; bool destPointSet = false; };
bool CalculateRoute(Game& g, const int32_t start[3], const int32_t dest[3], RouteResult& out);

// cWorldNodeData::GetClosestNode with the GPS's constraints
struct Constraints;
bool GetClosestNode(Game& g, const int32_t pos[3], ClosestNode& out, const int32_t* dir, const int32_t* minDist,
                    bool far);
bool GetClosestNode(Game& g, const int32_t pos[3], ClosestNode& out, const int32_t* dir, const int32_t* minDist,
                    bool far, const Constraints& constraints);

// cPositionConstraints for GetClosestNode: `network` +0 (0 any, 1 water, 2 land), `restricted` +0xB. The default is the
// GPS's.
struct Constraints { int network = 2; bool restricted = true; };

// NetworkAStarHelper(from, goal, cop, attempts, flags, next): the node after `from` on the way to `goal`, over a cAStarEngine
// with 255 nodes and then twice with the GPS's 850 (attempts ends at 2 when all three ran out; 3 when found), with
// cWorldNodePathControl (the GPS's control for flag 0x20000). cop (cAStarRequest +0x22) also takes nodes switched off.
bool NetworkAStarHelper(const RoadNetwork& rn, int from, int goal, bool cop, int& attempts, uint32_t flags, int& next);

bool same(uint32_t a, uint32_t b);   // cNodeId::operator==
void Normalise2(int32_t v[2]);       // Normalise(tv2d &, tv2d const &)
void Normalise3(int32_t v[3]);       // Normalise(tv3d &, tv3d const &)

// gps_tables.bin: SetupSpritePalettes' palette map, Render's route colours and ResolvePos's rectangles
bool LoadTables(const std::string& dataDir);
void ResolvePos(int32_t pos[3]);   // a position in one of the rectangles becomes that entry's point
uint8_t PaletteMap(int palette);
void RouteColour(int index, float rgb[3]);   // palettes 1..12, as 0..255

// cGlVtx2dPC: a position in the marker's plane and its colour (r, g, b, a)
struct PolyVert { int16_t x, y; uint8_t rgba[4]; };
// cGPS::GenerateWorldPolyVerts (from cGPS::Init, from cRadar::StartupFromPDA): the five four-vertex strips a world
// marker is drawn with, an arrowhead pointing along +y and its edges fading out. Their colours are set by
// DrawWorldMarkersBetweenPoints before it draws (the strips are one table, as the original's).
void GenerateWorldPolyVerts();
const PolyVert (&WorldPolyVerts())[5][4];

}   // namespace Gps

// cGPS (gRadar + 0xA0) for the normal radar, and the HUDImpl calls a script makes of it.
//
// PlanRoute keeps the route (+0x40, up to 100 nodes) and, from the second node on, the spacing of the world markers
// along it (+0x1D0). Each frame (cGame::Render) Process follows the player along it (ProcessRouteNodes: the segment
// he is on, +0xB76, advances within 20 units of its end; more than 50 units off it, or 20 past either end, the route
// is planned again to the closest node at least 5 on, the rest kept, after a pause of 10 frames when there was no
// route), finds the segments with an end within 150 units of him on both axes (every other frame, +0xB70) and on the
// frames between turns those with an end on the radar into screen points (DrawSpritesBetweenPoints, at most 148),
// which Render (from cRadar::RenderMapTexturedAndGPS) joins into strips four pixels wide in the route's palette
// colour. A route the player planned (not a script's) ends within 15 units of its destination (ProcessEndOfRoute).
//
// With the save's GPS markers setting (the code section's settings, bit 24; off in a new game) Process also lays
// arrows along the road on the segments near him (DrawWorldMarkersBetweenPoints): one every 15 units, carried over
// from segment to segment (+0x1D0), only those ahead of him on his own segment, and one at the end of the route
// turned towards the destination. Process draws them as it goes (in cGame::Render); the port keeps each one's
// LoadModelMatrix matrix for Game::render to draw over the world.
//
// Not ported: the PDA's full-screen map (cRadar mode 1) and its 20 route sprites, the player's own destination blip
// (+0xB00) (all three made and used by the PDA's map app, Gui::cMapApp, which the port does not have) and the HUD's
// GPS button (cHudApp::DisableGPSToggleButton, PlotGPSRouteWithStart's button palettes).
class GpsRoute {
public:
    using Vertex = std::array<int16_t, 2>;   // cGlVtx2dP: in the 768-high screen, y up
    struct WorldMarker { float matrix[16]; };   // cGlInterface::LoadModelMatrix's, column-major

    // HUDImpl::PlotGPSRoute(dest, keepRoute, text): a scripted destination (palette 7) and, unless keepRoute, the
    // route to it from the player
    // (HUDImpl::PlotGPSRouteWithStart from the player; markerPos: where the marker the script gives stands, null for none)
    void plot(Game& g, const int32_t dest[3], bool keepRoute, uint32_t text = 0x4D, uint32_t palette = 7,
              const int32_t* markerPos = nullptr);
    void removeAllScripted() { scriptedCount_ = 0; scriptedRoute_ = -1; }   // cGPS::RemoveAllScriptedGPSDestination
    void clearRoute();                                                      // cGPS::ClearRoute
    void clearScripted(bool removeDestinations);   // HUDImpl::ClearScriptedGPSRoute
    void removeScripted(const int32_t pos[3]);     // cGPS::RemoveScriptedGPSDestination
    int scriptedDestinations() const { return scriptedCount_; }
    void process(Game& g);                         // Process
    // Render: the strips to draw and their colour (premultiplied by the alpha, as Color4f is given)
    void render(std::vector<std::vector<Vertex>>& strips, float rgba[4]) const;
    // the world markers the last Process drew, each the five strips of Gps::WorldPolyVerts
    const std::vector<WorldMarker>& worldMarkers() const { return markers_; }
    bool active() const { return active_; }
    bool setPlayerDestination(Game& g, const int32_t dest[3]);
    void clearPlayerDestination();
    const int32_t* destination() const { return finalDest_; }
    void routePoints(const Game& g, std::vector<std::array<int32_t, 3>>& out) const;
    int nodeCount() const { return count_; }
    bool direct() const { return direct_; }
    int currentSegment() const { return current_; }
    void reset() { *this = GpsRoute(); }

private:
    struct Entry { int16_t x = 0, y = 0; uint8_t show = 0; uint16_t key = 0; };   // +0x370, 10 bytes each
    struct Destination { int32_t pos[3]; int32_t marker[3]; uint32_t text; uint8_t palette; };   // +0xA28, 32 each
    bool planRoute(Game& g, const int32_t start[3], const int32_t dest[3], bool append);   // PlanRoute
    void processRouteNodes(Game& g);
    void processEndOfRoute(Game& g, const int32_t dest[3]);
    void drawSpritesBetweenPoints(const Game& g, const int32_t a[3], const int32_t b[3], uint32_t keyA, uint32_t keyB);
    // route: eRoute, 0 from the start, 2 between nodes, 1 to the destination, 3 straight (direct)
    void drawWorldMarkersBetweenPoints(int32_t spacing, const int32_t a[3], const int32_t b[3], int32_t remaining,
                                       int route);
    void showRoute(bool show);
    void setupSpritePalettes();
    void addScriptedDestination(const int32_t pos[3], uint32_t text, uint32_t palette, const int32_t marker[3]);
    void nodePos(const Game& g, int i, int32_t out[3]) const;

    Gps::Target start_, dest_;       // +0, +0x20
    uint32_t nodes_[101] = {};       // +0x40
    int32_t spacing_[101] = {};      // +0x1D0: the world markers' spacing, from the second node
    Entry entries_[150];             // +0x370
    uint32_t entryCount_ = 0;        // +0xA04
    uint8_t count_ = 0;              // +0xA0C
    bool onRadar_ = false;           // +0xA0E: a segment had an end on the radar
    bool active_ = false;            // +0xA18
    bool cleared_ = false;           // +0xA19
    int32_t planned_ = 0;            // +0xA1C
    Destination scripted_[5] = {};   // +0xA28
    uint8_t scriptedCount_ = 0;      // +0xAC8
    int32_t scriptedRoute_ = -1;     // +0xACC: the scripted destination being shown
    bool taxi_ = false;              // +0xAE0 (palette 7)
    int32_t destPoint_[3] = {};      // +0xAE8
    int32_t finalDest_[3] = {};      // +0xAF4
    bool direct_ = false;            // +0xB08
    uint8_t visible_[101] = {};      // +0xB09
    uint8_t visibleCount_ = 0;       // +0xB6D
    int32_t turn_ = 0;               // +0xB70
    int16_t current_ = -1;           // +0xB76
    int32_t onRoute_[3] = {};        // +0xB78: the player's point on his segment
    uint8_t rerouteDelay_ = 0;       // +0xB84
    int32_t remaining_ = 0;          // +0xB88: what is left of his segment
    float alpha_ = 1.f;              // +0xB8C
    bool shown_ = false;             // +0xB90
    uint8_t playerPalette_ = 0;      // +0x9FC: the palette of a route the player planned
    uint8_t palette_ = 0;            // the +0x368 sprite's palette (+0x1F), which Render colours the route by
    std::vector<WorldMarker> markers_;
};
