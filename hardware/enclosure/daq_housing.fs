FeatureScript 3132;
import(path : "onshape/std/geometry.fs", version : "3132.0");

// Test stand DAQ (ESP32) rev A housing: Base (plinth + standoffs + label shelves) and Cap (open terminal bays).
// Board frame from the mechanical reference: X right 0..72, Y up 0..56 from the board's bottom-left corner,
// Z up from the PCB TOP surface. World Z = board Z + ZOFF (the KiCad STEP puts the PCB bottom at world Z = 0).

const ZOFF = 1.6;
const FONT = "OpenSans-Bold.ttf";
const DEBOSS = 1.0;   // label depth, mm (base shelves are solid, 9 deep)
const CAP_DEBOSS = 1.0;   // cap roof label depth, mm (roof is 2.0 thick)
const TXT_BOX = 10;   // mm, raw text height before scaling
const BTN = [80.6, 25.0];   // PBS-105 pushbutton centre (board X, Y): M7 thread, 10 AF nut, 14.5 behind panel

function P3(x is number, y is number, z is number) returns Vector
{
    return vector(x, y, z + ZOFF) * millimeter;
}

function mkBox(context is Context, id is Id, x0 is number, y0 is number, z0 is number, x1 is number, y1 is number, z1 is number) returns Query
{
    fCuboid(context, id, { "corner1" : P3(min(x0, x1), min(y0, y1), min(z0, z1)), "corner2" : P3(max(x0, x1), max(y0, y1), max(z0, z1)) });
    return qCreatedBy(id, EntityType.BODY);
}

function cyl(context is Context, id is Id, x is number, y is number, r is number, z0 is number, z1 is number) returns Query
{
    fCylinder(context, id, { "bottomCenter" : P3(x, y, z0), "topCenter" : P3(x, y, z1), "radius" : r * millimeter });
    return qCreatedBy(id, EntityType.BODY);
}

function prism(context is Context, id is Id, pts is array, z0 is number, z1 is number) returns Query
{
    const sk = newSketchOnPlane(context, id + "sk", { "sketchPlane" : plane(P3(0, 0, z0), vector(0, 0, 1), vector(1, 0, 0)) });
    const n = size(pts);
    for (var i = 0; i < n; i += 1)
    {
        const a = pts[i];
        const b = pts[(i + 1) % n];
        skLineSegment(sk, "l" ~ i, { "start" : vector(a[0], a[1]) * millimeter, "end" : vector(b[0], b[1]) * millimeter });
    }
    skSolve(sk);
    opExtrude(context, id + "ex", {
                "entities" : qSketchRegion(id + "sk"),
                "direction" : vector(0, 0, 1),
                "endBound" : BoundingType.BLIND,
                "endDepth" : (z1 - z0) * millimeter
            });
    opDeleteBodies(context, id + "del", { "entities" : qCreatedBy(id + "sk", EntityType.BODY) });
    return qCreatedBy(id + "ex", EntityType.BODY);
}

function solidAt(x is number, y is number, z is number) returns Query
{
    return qContainsPoint(qBodyType(qEverything(EntityType.BODY), BodyType.SOLID), P3(x, y, z));
}

function vEdgeAt(body is Query, x is number, y is number, z is number) returns Query
{
    return qContainsPoint(qOwnedByBody(body, EntityType.EDGE), P3(x, y, z));
}

function subtractFrom(context is Context, id is Id, target is Query, tools is Query)
{
    opBoolean(context, id, { "tools" : tools, "targets" : target, "operationType" : BooleanOperationType.SUBTRACTION });
}

// Raw text solid: OpenSans Bold, TXT_BOX tall, extruded TXT_BOX up from world z = 0.
function textTool(context is Context, id is Id, txt is string) returns Query
{
    const sk = newSketchOnPlane(context, id + "sk", { "sketchPlane" : plane(vector(0, 0, 0) * millimeter, vector(0, 0, 1), vector(1, 0, 0)) });
    skText(sk, "t", {
                "text" : txt,
                "fontName" : FONT,
                "firstCorner" : vector(0, 0) * millimeter,
                "secondCorner" : vector(TXT_BOX * 1.5 * length(txt) + 10, TXT_BOX) * millimeter
            });
    skSolve(sk);
    opExtrude(context, id + "ex", {
                "entities" : qSketchRegion(id + "sk", true),
                "direction" : vector(0, 0, 1),
                "endBound" : BoundingType.BLIND,
                "endDepth" : TXT_BOX * millimeter
            });
    opDeleteBodies(context, id + "del", { "entities" : qCreatedBy(id + "sk", EntityType.BODY) });
    return qCreatedBy(id + "ex", EntityType.BODY);
}

// A label cutter whose capital height is capH (or shrunk to fit maxLen), centred at (cx, cy),
// rotated angDeg about Z, reaching spec[7] (default DEBOSS) below the surface at board-Z zSurf.
function labelTool(context is Context, id is Id, spec is array, hRef is number) returns Query
{
    const txt = spec[0];
    const capH = spec[1];
    const cx = spec[2];
    const cy = spec[3];
    const zSurf = spec[4];
    const angDeg = spec[5];
    const maxLen = spec[6];
    const depth = size(spec) > 7 ? spec[7] : DEBOSS;
    const tool = textTool(context, id, txt);
    const bb = evBox3d(context, { "topology" : tool, "tight" : true });
    const w = (bb.maxCorner[0] - bb.minCorner[0]) / millimeter;
    var s = capH / hRef;
    if (maxLen > 0 && w * s > maxLen)
        s = maxLen / w;
    const c = (bb.minCorner + bb.maxCorner) / 2;
    const zBottom = (zSurf + ZOFF - depth) * millimeter;
    const target = vector(cx * millimeter, cy * millimeter, zBottom + (TXT_BOX * s / 2) * millimeter);
    const T = transform(target - c) * rotationAround(line(c, vector(0, 0, 1)), angDeg * degree) * scaleUniformly(s, c);
    opTransform(context, id + "tr", { "bodies" : tool, "transform" : T });
    return tool;
}

// "+" / "-" glyphs drawn as bars (font minus signs are too thin to print).
function signTool(context is Context, id is Id, cx is number, cy is number, sz is number, zSurf is number, plus is boolean) returns Query
{
    const t = sz * 0.26;
    var q = [mkBox(context, id + "h", cx - sz / 2, cy - t / 2, zSurf - DEBOSS, cx + sz / 2, cy + t / 2, zSurf + 1)];
    if (plus)
        q = append(q, mkBox(context, id + "v", cx - t / 2, cy - sz / 2, zSurf - DEBOSS, cx + t / 2, cy + sz / 2, zSurf + 1));
    return qUnion(q);
}

annotation { "Feature Type Name" : "DAQ housing" }
export const daqHousing = defineFeature(function(context is Context, id is Id, definition is map)
    precondition
    {
        annotation { "Name" : "Roof labels", "Default" : true }
        definition.roofLabels is boolean;
        annotation { "Name" : "Button label", "Default" : "BUTTON" }
        definition.btnLabel is string;
    }
    {
        // ---------- text calibration: height of a capital H at TXT_BOX ----------
        const href = textTool(context, id + "href", "H");
        const hb = evBox3d(context, { "topology" : href, "tight" : true });
        const hRef = (hb.maxCorner[1] - hb.minCorner[1]) / millimeter;
        opDeleteBodies(context, id + "hrefDel", { "entities" : href });

        // ======================= BASE =======================
        // Plinth Z -9..0: the PCB sits in a pocket on three standoffs with its top flush with the shelves.
        // Right edge sized for the BUTTON label, top edge for the two-line LOAD CELL label.
        const BX1 = 92.0;
        const BY1 = 71.5;
        const blk = mkBox(context, id + "bBlk", -13, -13, -9, BX1, BY1, 0);
        opFillet(context, id + "bFil", {
                    "entities" : qUnion([vEdgeAt(blk, -13, -13, -4), vEdgeAt(blk, BX1, -13, -4), vEdgeAt(blk, BX1, BY1, -4), vEdgeAt(blk, -13, BY1, -4)]),
                    "radius" : 4 * millimeter
                });
        // Pocket: board outline + 0.5 mm, floor 5 mm below the PCB bottom (pin tips need >= 4).
        subtractFrom(context, id + "bPocketCut", solidAt(-10, 30, -5), mkBox(context, id + "bPocket", -0.5, -0.5, -6.6, 72.5, 56.5, 0.1));

        // Standoffs (D8) and support rails under the terminal rows (clear of all THT pins by >= 1.4 mm).
        var adds = [solidAt(-10, 30, -5)];
        const holes = [[60.8, 40.0], [68.0, 4.5], [3.9, 26.7]];
        for (var i = 0; i < 3; i += 1)
            adds = append(adds, cyl(context, id + ("so" ~ i), holes[i][0], holes[i][1], 4.0, -6.7, -1.6));
        const rails = [
            [1.2, 1.0, 2.8, 22.6], [8.2, 1.0, 9.8, 22.6],        // under J1/J8 (pins at X 5.5)
            [12.0, 1.2, 33.5, 2.8], [12.0, 8.2, 33.5, 9.8],      // under J9/J10 (pins at Y 5.5)
            [1.0, 47.3, 38.5, 49.3], [1.0, 54.6, 38.5, 55.8]     // under J2-J5 (pins at Y 52.0)
        ];
        for (var i = 0; i < size(rails); i += 1)
            adds = append(adds, mkBox(context, id + ("rail" ~ i), rails[i][0], rails[i][1], -6.7, rails[i][2], rails[i][3], -1.7));
        opBoolean(context, id + "bUnion", { "tools" : qUnion(adds), "operationType" : BooleanOperationType.UNION });
        const base = solidAt(-10, 30, -5);

        var bCut = [];
        // M3 heat-set insert holes (D4.0 x 6): PCB standoffs and the four cap lugs.
        for (var i = 0; i < 3; i += 1)
            bCut = append(bCut, cyl(context, id + ("bIns" ~ i), holes[i][0], holes[i][1], 2.0, -7.6, -1.5));
        const lugs = [[-7.0, 36.0], [39.5, -7.5], [70.5, -7.5], [79.5, 40.0]];
        for (var i = 0; i < size(lugs); i += 1)
            bCut = append(bCut, cyl(context, id + ("lIns" ~ i), lugs[i][0], lugs[i][1], 2.0, -6.0, 0.1));
        // SD header: 1 mm channel so a female connector slides onto the pins.
        bCut = append(bCut, mkBox(context, id + "sdCh", 46.9, -13.1, -1.0, 64.4, -0.4, 0.1));
        // Pushbutton (PBS-105): recess under the turret so the solder tabs and wire bends have room.
        bCut = append(bCut, cyl(context, id + "btnPocket", BTN[0], BTN[1], 5.2, -3.0, 0.1));
        // Rubber-foot recesses (D10 x 1) on the underside.
        const feet = [[-7, -7], [BX1 - 6, -7], [-7, BY1 - 6], [BX1 - 6, BY1 - 6]];
        for (var i = 0; i < size(feet); i += 1)
            bCut = append(bCut, cyl(context, id + ("foot" ~ i), feet[i][0], feet[i][1], 5.0, -9.1, -8.0));

        // Labels: [text, capital height, cx, cy, surface Z, rotation deg, max length]
        const baseLabels = [
            // left shelf: battery + arm key (wire entries face -X); per-wire labels use the full shelf width,
            // the group names sit above (ARM KEY, two lines) and below (BATT 3S) their pairs.
            ["BAT+", 3.0, -6.75, 8.60, 0, 0, 10.6],
            ["GND", 3.0, -6.75, 3.52, 0, 0, 10.6],
            ["IN", 3.0, -6.75, 20.00, 0, 0, 10.6],
            ["OUT", 3.0, -6.75, 14.92, 0, 0, 10.6],
            ["ARM", 2.6, -8.0, 28.7, 0, 0, 8.8],
            ["KEY", 2.6, -8.0, 25.3, 0, 0, 8.8],
            ["BATT 3S", 2.6, -5.3, -2.7, 0, 0, 13.8],
            // front shelf: igniters (per-wire +/- glyphs are drawn separately)
            ["IGN 1", 3.0, 17.04, -9.0, 0, 0, 10.4],
            ["IGN 2", 3.0, 28.44, -9.0, 0, 0, 10.4],
            ["SD", 2.0, 45.35, -9.0, 0, 90, 5.0],
            // SD header pins, on the channel floor (2.54 pitch caps the height at 2.0)
            ["GND", 2.0, 62.00, -9.0, -1.0, 90, 6.6],
            ["VCC", 2.0, 59.46, -9.0, -1.0, 90, 6.6],
            ["MISO", 2.0, 56.92, -9.0, -1.0, 90, 6.6],
            ["MOSI", 2.0, 54.38, -9.0, -1.0, 90, 6.6],
            ["SCK", 2.0, 51.84, -9.0, -1.0, 90, 6.6],
            ["CS", 2.0, 49.30, -9.0, -1.0, 90, 6.6],
            // top shelf: sensor terminals (wire entries face +Y), per-wire (2.54 pitch) then group
            ["SIG", 2.0, 4.90, 60.4, 0, 90, 6.6],
            ["RTN", 2.0, 2.36, 60.4, 0, 90, 6.6],
            ["5V", 2.0, 14.00, 60.4, 0, 90, 6.6],
            ["RTN", 2.0, 11.46, 60.4, 0, 90, 6.6],
            ["SIG", 2.0, 8.92, 60.4, 0, 90, 6.6],
            ["EXC+", 2.0, 25.70, 60.4, 0, 90, 6.6],
            ["EXC-", 2.0, 23.16, 60.4, 0, 90, 6.6],
            ["SIG+", 2.0, 20.62, 60.4, 0, 90, 6.6],
            ["SIG-", 2.0, 18.08, 60.4, 0, 90, 6.6],
            ["EXC+", 2.0, 37.40, 60.4, 0, 90, 6.6],
            ["EXC-", 2.0, 34.86, 60.4, 0, 90, 6.6],
            ["SIG+", 2.0, 32.32, 60.4, 0, 90, 6.6],
            ["SIG-", 2.0, 29.78, 60.4, 0, 90, 6.6],
            // group names: single-line ones centred on the two-line LOAD / CELL block
            ["NTC", 2.5, 3.0, 67.4, 0, 0, 7.0],
            ["PRESS", 2.5, 11.6, 67.4, 0, 0, 8.6],
            ["BRIDGE", 2.5, 21.89, 67.4, 0, 0, 10.2],
            ["LOAD", 2.5, 33.1, 69.1, 0, 0, 10.6],
            ["CELL", 2.5, 33.1, 65.7, 0, 0, 10.6]
        ];
        for (var i = 0; i < size(baseLabels); i += 1)
            bCut = append(bCut, labelTool(context, id + ("bl" ~ i), baseLabels[i], hRef));
        // Pushbutton label on the right shelf, in front of the turret (empty string = no label).
        if (definition.btnLabel != "")
            bCut = append(bCut, labelTool(context, id + "btnLbl", [definition.btnLabel, 2.7, 83.5, 13.0, 0, 0, 15.2], hRef));
        // Igniter per-wire glyphs: BUS = +, switched OUT = -
        bCut = append(bCut, signTool(context, id + "s1p", 14.50, -3.6, 3.6, 0, true));
        bCut = append(bCut, signTool(context, id + "s1m", 19.58, -3.6, 3.6, 0, false));
        bCut = append(bCut, signTool(context, id + "s2p", 25.90, -3.6, 3.6, 0, true));
        bCut = append(bCut, signTool(context, id + "s2m", 30.98, -3.6, 3.6, 0, false));

        subtractFrom(context, id + "bCut", base, qUnion(bCut));
        setProperty(context, { "entities" : base, "propertyType" : PropertyType.NAME, "value" : "Base" });
        setProperty(context, { "entities" : base, "propertyType" : PropertyType.APPEARANCE, "value" : color(0.17, 0.18, 0.20) });

        // ======================= CAP =======================
        // Outline: everything except the three terminal bays (left J1/J8, bottom J9/J10, top J2-J5).
        const R = [[34.0, -3.0], [75.0, -3.0], [75.0, 67.5], [39.0, 67.5], [39.0, 48.2], [-3.0, 48.2],
                [-3.0, 23.8], [11.2, 23.8], [11.2, 11.2], [34.0, 11.2]];
        // Cavity: 2.0 outer walls, 1.2 bay ribs; open (no wall) between the top bay and the light pipes.
        const Rin = [[35.2, -1.0], [73.0, -1.0], [73.0, 65.5], [40.2, 65.5], [40.2, 56.5], [38.0, 56.5], [38.0, 48.2],
                [39.0, 48.2], [39.0, 47.0], [-1.0, 47.0], [-1.0, 25.0], [12.4, 25.0], [12.4, 12.4], [35.2, 12.4]];
        const capBlk = prism(context, id + "cR", R, 0, 21);
        const convex = [[34.0, -3.0], [75.0, -3.0], [75.0, 67.5], [39.0, 67.5], [-3.0, 48.2], [-3.0, 23.8], [11.2, 11.2]];
        var cEdges = [];
        for (var i = 0; i < size(convex); i += 1)
            cEdges = append(cEdges, vEdgeAt(capBlk, convex[i][0], convex[i][1], 10));
        opFillet(context, id + "cFil", { "entities" : qUnion(cEdges), "radius" : 1.0 * millimeter });

        var cCut = [prism(context, id + "cIn", Rin, -1, 19)];
        // Ribs over the PCB stop 2.5 above it (clears all SMD parts; D2/D20 are 2.4 tall and not under a rib).
        cCut = append(cCut, mkBox(context, id + "lift", -0.5, -0.5, -1, 72.5, 56.5, 2.5));
        // Rib between J10 and the buzzer rises over the buzzer body.
        cCut = append(cCut, mkBox(context, id + "bzRelief", 33.9, 3.5, -1, 35.3, 9.5, 9.5));
        // Head of the H3 PCB screw sits under the left-bay rib.
        cCut = append(cCut, cyl(context, id + "h3Relief", 3.9, 26.7, 3.6, -1, 4.5));
        // Front wall: SD header pins pass through; USB-C overmold slot above.
        cCut = append(cCut, mkBox(context, id + "sdNotch", 46.9, -3.5, -1, 64.4, -0.5, 5.0));
        cCut = append(cCut, mkBox(context, id + "usbSlot", 50.2, -3.5, 9.7, 64.2, -0.5, 18.7));
        subtractFrom(context, id + "cShell", capBlk, qUnion(cCut));

        // Screw lugs (full height so the cap prints roof-down without support) + light-pipe collars.
        var cAdd = [];
        const lugBridge = [[-7.0, 31.5, -2.0, 40.5], [35.0, -7.5, 44.0, -2.0], [66.0, -7.5, 75.0, -2.0], [74.0, 35.5, 79.5, 44.5]];
        for (var i = 0; i < size(lugs); i += 1)
        {
            cAdd = append(cAdd, cyl(context, id + ("lug" ~ i), lugs[i][0], lugs[i][1], 4.5, 0, 21));
            cAdd = append(cAdd, mkBox(context, id + ("lugB" ~ i), lugBridge[i][0], lugBridge[i][1], 0, lugBridge[i][2], lugBridge[i][3], 21));
        }
        const pipes = [45.6, 49.5, 53.4];   // D12 blue, D11 green, D10 red at X 41.0
        for (var i = 0; i < 3; i += 1)
            cAdd = append(cAdd, cyl(context, id + ("col" ~ i), 41.2, pipes[i], 1.9, 16.0, 19.5));
        // Pushbutton turret on the right wall, next to the DevKit right header row (IO16/IO17/GND).
        cAdd = append(cAdd, cyl(context, id + "btnTur", BTN[0], BTN[1], 6.8, 0, 21));
        cAdd = append(cAdd, mkBox(context, id + "btnTurB", 74.0, BTN[1] - 6.8, 0, BTN[0], BTN[1] + 6.8, 21));
        cAdd = append(cAdd, solidAt(72, 30, 19.5));
        opBoolean(context, id + "cUnion", { "tools" : qUnion(cAdd), "operationType" : BooleanOperationType.UNION });
        const cap = solidAt(72, 30, 19.5);

        var hCut = [];
        for (var i = 0; i < size(lugs); i += 1)
        {
            hCut = append(hCut, cyl(context, id + ("lugH" ~ i), lugs[i][0], lugs[i][1], 1.7, -1, 22));
            hCut = append(hCut, cyl(context, id + ("lugCb" ~ i), lugs[i][0], lugs[i][1], 3.1, 5.0, 22));
        }
        for (var i = 0; i < 3; i += 1)
            hCut = append(hCut, cyl(context, id + ("pipe" ~ i), 41.2, pipes[i], 1.05, 15, 22));
        // Turret: open-bottom bore for the button body (D9.8 shoulder), M7 panel hole, wire pass-through into the cap.
        hCut = append(hCut, cyl(context, id + "btnBore", BTN[0], BTN[1], 5.2, -1, 19));
        hCut = append(hCut, cyl(context, id + "btnHole", BTN[0], BTN[1], 3.6, 18, 22));
        hCut = append(hCut, mkBox(context, id + "btnWire", 72.0, BTN[1] - 3.0, 12.5, 76.5, BTN[1] + 3.0, 17.0));
        // EN / BOOT poke holes
        hCut = append(hCut, cyl(context, id + "enH", 47.9, 16.3, 1.75, 18, 22));
        hCut = append(hCut, cyl(context, id + "bootH", 66.5, 16.3, 1.75, 18, 22));
        // Buzzer grille
        hCut = append(hCut, cyl(context, id + "gr0", 40.45, 6.5, 1.25, 18, 22));
        for (var k = 0; k < 6; k += 1)
        {
            const a = k * 60 * degree;
            hCut = append(hCut, cyl(context, id + ("gr" ~ (k + 1)), 40.45 + 3.6 * cos(a), 6.5 + 3.6 * sin(a), 1.25, 18, 22));
        }
        if (definition.roofLabels)
        {
            // [text, capital height, cx, cy, surface Z, rotation, max length, depth]
            const roofLabels = [
                ["TEST STAND DAQ", 3.2, 53.5, 37.2, 21, 0, 40, CAP_DEBOSS],
                ["DISARM BEFORE WIRING", 2.3, 53.5, 30.5, 21, 0, 40, CAP_DEBOSS],
                ["EN", 2.8, 47.9, 20.8, 21, 0, 8, CAP_DEBOSS],
                ["BOOT", 2.8, 66.5, 20.8, 21, 0, 12, CAP_DEBOSS],
                ["USB", 3.2, 57.2, 3.9, 21, 0, 10, CAP_DEBOSS],
                ["R", 2.4, 44.5, 53.4, 21, 0, 3, CAP_DEBOSS],
                ["G", 2.4, 44.5, 49.5, 21, 0, 3, CAP_DEBOSS],
                ["B", 2.4, 44.5, 45.6, 21, 0, 3, CAP_DEBOSS]
            ];
            for (var i = 0; i < size(roofLabels); i += 1)
                hCut = append(hCut, labelTool(context, id + ("rl" ~ i), roofLabels[i], hRef));
        }
        subtractFrom(context, id + "cHoles", cap, qUnion(hCut));
        setProperty(context, { "entities" : cap, "propertyType" : PropertyType.NAME, "value" : "Cap" });
        setProperty(context, { "entities" : cap, "propertyType" : PropertyType.APPEARANCE, "value" : color(0.93, 0.47, 0.13, 0.85) });
    });
