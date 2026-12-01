// ============================================================================
// MLB Scorebug — Apple-Minimalist Enclosure Parameters (Units: mm)
// Target hardware: Waveshare ESP32-S3-LCD-3.16
// All dimensions verified against official mechanical drawing + live firmware.
//
// RIGHT-HANDED ASSEMBLY COORDINATE FRAME (viewing front glass at Z = 0):
//   +Y = UP (top of display)
//   -Y = DOWN (bottom of display)
//   +Z = BACKWARD (into enclosure toward rear shell)
//   -X = RIGHT side of display when viewing front (right-hand rule: (-X) x (+Y) = -Z toward viewer)
//   +X = LEFT  side of display when viewing front
// ============================================================================

// --- Global Resolution ---
$fn = 72;

// --- Firmware Landscape Orientation Toggle ---
// Verified against src/display/display_driver.cpp (`rotate_sram_to_fb`, flipped=false):
//   landscape_ccw = true  -> USB-C on RIGHT (-X), SWITCH/BOOT/RST on BOTTOM (-Y), Wi-Fi on LEFT (+X)
//   landscape_ccw = false -> USB-C on LEFT  (+X), SWITCH/BOOT/RST on TOP    (+Y), Wi-Fi on RIGHT (-X)
landscape_ccw = true;
usb_dir       = landscape_ccw ? -1 : 1; // X sign of USB-C end (-1 = RIGHT when viewing front)
btn_dir       = landscape_ccw ? -1 : 1; // Y sign of SWITCH/BOOT/RST edge (-1 = BOTTOM)

// ============================================================================
// 1. Exact Waveshare ESP32-S3-LCD-3.16 Board Geometry (Landscape X = Long Axis)
// ============================================================================
pcb_len        = 78.85;   // Long axis (portrait H)
pcb_wid        = 33.35;   // Short axis (portrait W)
pcb_thick      = 1.50;    // 3.90 - 2.40

// Corner mounting holes (4x) & rear brass standoffs + protective backplate
hole_span_len  = 72.75;
hole_span_wid  = 27.35;
hole_inset_usb = 3.00;    // From USB-C edge
hole_inset_y   = 3.00;    // From top & bottom edges (33.35 - 27.35)/2 = 3.00
hole_inset_rf  = pcb_len - hole_span_len - hole_inset_usb; // 3.10 mm from Wi-Fi edge

// LCD module outer & active area
lcd_len        = 76.60;   // ±0.15 mm
lcd_wid        = 31.20;   // ±0.15 mm
lcd_thick      = 2.40;    // Front glass surface to front of PCB

active_len     = 67.65;   // Visible pixels width (landscape)
active_wid     = 26.40;   // Visible pixels height (landscape)
lcd_margin_y   = 2.40;    // Symmetric top/bottom LCD glass border (26.40 + 2*2.40 = 31.20)

// Verified from all 3 orthographic drawing views (front + side + rear):
//   6.35 mm wide flex/driver-IC bezel is on the USB-C / SWITCH end
//   2.60 mm narrow bezel is on the Wi-Fi antenna / ESP32-S3 end
lcd_margin_usb = 6.35;
lcd_margin_rf  = 2.60;
assert(abs((active_len + lcd_margin_usb + lcd_margin_rf) - lcd_len) < 0.01,
       "LCD length math mismatch!");

// Z-axis stack measured from front of LCD glass
board_pcb_front_z = lcd_thick;          // 2.40 mm
board_pcb_back_z  = 3.90;               // 2.40 + 1.50 mm
// Total depth from front LCD glass to back of brass standoffs / factory clear acrylic backplate.
// (Set to 7.50 if removing the factory clear acrylic rear plate.)
board_total_depth = 9.30;

// ============================================================================
// 2. Optical Centering Coordinate Frame
//    Origin (X=0, Y=0) = DEAD CENTER of BOTH active screen AND outer front face!
//    Z = 0.00          = Outer front bezel face; +Z goes backward to rear shell.
// ============================================================================
// Center of LCD & PCB relative to Active Area center (0, 0):
// Shifts +1.875 mm toward USB-C end (`usb_dir`) to compensate for 6.35 vs 2.60 mm bezel asymmetry.
board_cx = usb_dir * (lcd_margin_usb - lcd_margin_rf) / 2.0; // -1.875 when CCW (RIGHT)
board_cy = 0.0;

// Derived board edge coordinates in enclosure frame
pcb_usb_x = board_cx + usb_dir * (pcb_len / 2.0); // -41.300 (RIGHT when CCW)
pcb_rf_x  = board_cx - usb_dir * (pcb_len / 2.0); // +37.550 (LEFT when CCW)
pcb_btn_y = btn_dir  * (pcb_wid / 2.0);           // -16.675 (BOTTOM when CCW)
pcb_hdr_y = -btn_dir * (pcb_wid / 2.0);           // +16.675 (TOP when CCW)

// Rear component coordinates (exact from drawing, in enclosure frame)
hole_usb_x = pcb_usb_x - usb_dir * hole_inset_usb; // -38.300
hole_rf_x  = hole_usb_x - usb_dir * hole_span_len; // +34.450
boot_x     = hole_usb_x - usb_dir * 22.72;         // -15.580
rst_x      = boot_x     - usb_dir * 10.77;         //  -4.810
switch_x   = pcb_usb_x  - usb_dir * 12.50;         // -28.800 (spans ~-24.5..-33.0)
uart_x     = hole_usb_x - usb_dir * 19.45;         // -18.850
usb_hdr_x  = uart_x     - usb_dir * 16.97;         //  -1.880
i2c_hdr_x  = usb_hdr_x  - usb_dir * 16.97;         // +15.090

// ============================================================================
// 3. Monolithic Apple-Style Outer Envelope & FDM Tolerances (0.4 mm nozzle)
// ============================================================================
tol_fit        = 0.22;    // Mechanical sliding / snap clearance
tol_pcb        = 0.30;    // Per-side rigid FR4 PCB registration pocket clearance
tol_lcd        = 0.45;    // Generous per-side radial LCD air gap (absorbs ±0.15 mm LCD + FDM corners!)

// Outer monolithic bar dimensions (centered on active screen at X=0, Y=0)
case_w         = 90.00;   // Exact horizontal margins: (90.00 - 67.65)/2 = 11.175 mm each side!
case_h         = 41.20;   // Exact vertical margins:   (41.20 - 26.40)/2 =  7.400 mm each side!
case_d         = 14.00;   // Slim monolithic profile (+0.60 mm for floating-glass zero-pinch stack;
                          // rear dovetail geometry is 100% unchanged -> fits existing printed stands!)
case_r         = 4.60;    // Smooth continuous outer corner radius

front_chamfer  = 0.80;    // Crisp 45° front perimeter micro-chamfer (zero overhang face-down)
rear_chamfer   = 0.80;    // Matching 45° rear perimeter micro-chamfer
seam_chamfer   = 0.40;    // Intentional 45° shadow-gap architectural parting line

// Front lip & internal Z planes (ZERO-PINCH FLOATING GLASS ARCHITECTURE!)
// 100% of Z clamping load is carried by the rigid FR4 PCB rim (Z = z_pcb_front = 3.85 mm).
// The IPS LCD glass floats 0.35 mm BEHIND the front bezel lip (Z = 1.45 vs 1.10) with
// 0.45 mm radial air clearance around all 4 edges & corners -> ZERO backlight pressure bleed!
front_lip_z    = 1.10;    // Razor-thin solid front bezel thickness
glass_air_gap  = 0.35;    // Guaranteed air gap between front bezel lip (1.10) & LCD glass (1.45)
z_glass        = front_lip_z + glass_air_gap;        //  1.45 (nominal LCD glass front surface)
z_pcb_front    = z_glass + board_pcb_front_z;        //  3.85 (rigid FR4 PCB seating ledge!)
z_pcb_back     = z_glass + board_pcb_back_z;         //  5.35 (back face of PCB)
z_standoff_nom = z_glass + board_total_depth;        // 10.75 (nominal back of standoffs / acrylic plate)
// Back shell floor sits 0.45 mm behind nominal standoff plane; annular corner rings at Z = 10.85
// leave a gentle 0.10 mm non-crushing margin + Ø3.9 mm central M2 screw-head relief wells!
board_z_margin = 0.45;
z_board_back   = z_standoff_nom + board_z_margin;    // 11.20 (rear cavity floor)
z_split        = 5.80;                               // Front bezel / back shell parting plane
rear_wall_z    = case_d - z_board_back;              //  2.80 mm rear wall (1.80 dovetail + 1.00 backing!)

assert(rear_wall_z >= 2.60, "Rear wall too thin for flush dovetail!");
assert((case_w/2.0 - abs(pcb_usb_x)) >= 3.50, "USB-C end outer bezel wall too thin!");
assert((case_w/2.0 - abs(pcb_rf_x))  >= 4.50, "Wi-Fi end should preserve RF clearance!");

// Screen aperture (+0.55 mm per side -> 68.75 x 27.50 mm, dead centered! Crisp wide viewing angle)
aperture_clr   = 0.55;
aperture_w     = active_len + 2 * aperture_clr;      // 68.75
aperture_h     = active_wid + 2 * aperture_clr;      // 27.50
aperture_r     = 1.00;                               // Subtle micro-radius on aperture corners
aperture_flat  = 0.50;                               // Razor knife-edge front thickness before 45° rear bevel
aperture_bevel = front_lip_z - aperture_flat;        // 0.60 mm 45° rear bevel (eliminates edge shadow)

// Perimeter wall thickness
wall_side_y    = 1.60;    // Solid outer perimeter wall on top/bottom edges
wall_end_rf    = 1.80;    // Clean RF-transparent plastic wall at Wi-Fi end

// ============================================================================
// 4. Precision Perimeter Registration Skirt + Self-Tensioning Wedge Snap-Fits
// ============================================================================
// Continuous stepped male alignment skirt on back_shell locks X & Y rigidly (±0.12 mm fit!)
// eliminating ALL side-to-side and up-and-down seam movement!
reg_clr        = 0.12;    // Tight locating slip fit per side (Bambu A1 precision)
reg_lip_thick  = 1.15;    // Rigid perimeter alignment lip thickness
reg_lip_h      = 1.20;    // Engagement depth into front_bezel (Z = 4.60 .. 5.80)
reg_z_top      = z_split - reg_lip_h; // 4.60 mm (leaves full 0.75 mm PCB pocket depth below!)

// 4x balanced internal cantilever snap tabs (2 top, 2 bottom), placed strictly clear of
// SWITCH (-24.5..-33.2), BOOT (-13.8..-17.4), RST (-3.0..-6.6), and corner standoffs.
// Bottom-right tab at -21.0 sits cleanly between BOOT & SWITCH for balanced 4-corner clamping!
snap_hdr_xs    = [ -usb_dir * 23.0,  usb_dir * 25.0 ]; // Header edge (TOP when CCW)
snap_hdr_ws    = [ 7.5, 7.5 ];
snap_btn_xs    = [ -usb_dir * 23.0,  usb_dir * 21.0 ]; // Button edge (BOTTOM when CCW; -21.0 between BOOT & SWITCH!)
snap_btn_ws    = [ 7.5, 5.0 ];

// Self-tensioning 45° wedge snap geometry (0.55 mm true radial undercut, ~1.4% low PLA strain!)
snap_arm_thick = 1.05;    // Flexible cantilever beam (L = 7.7 mm -> ~1.4% strain, crisp & reusable!)
snap_arm_y_out = case_h / 2.0 - wall_side_y - reg_clr;        // 18.88 mm (0.12 mm from bezel wall)
snap_arm_y_in  = snap_arm_y_out - snap_arm_thick;             // 17.83 mm (1.15 mm flex clearance to PCB!)
snap_barb_out  = 0.67;    // Reaches 19.55 mm -> 0.55 mm TRUE radial engagement past 19.00 mm wall!
snap_z_tip     = 2.00;    // Leading tip of snap arm (45° chamfer 2.00 -> 2.67 for easy snap-in)
snap_z_barb0   = 2.67;    // Front of barb crest
snap_z_barb1   = 3.35;    // Rear of barb crest (wedges cleanly onto catch_z1 = 3.30!)
snap_z_ramp1   = 4.02;    // 45° self-supporting underside wedge ramp (prints zero-overhang on back_shell!)

// Bezel catch recess: catch_z1 (3.30) sits 0.05 mm tighter than snap_z_barb1 (3.35) so the
// 45° barb wedge actively PULLS the back shell forward until the Z=5.60 parting seam closes DEAD-FLUSH!
catch_z0       = snap_z_barb0 - 0.17; // 2.50 mm
catch_z1       = snap_z_barb1 - 0.05; // 3.30 mm (self-tensioning wedge preload!)
catch_depth    = snap_barb_out + 0.03;// 0.70 mm into outer bezel wall (leaves 0.90 mm solid outer skin)

// Discreet bottom seam pry notch
pry_w          = 4.20;
pry_h          = 1.20;    // 0.60 mm in bezel + 0.60 mm in back shell
pry_depth      = 0.90;

// ============================================================================
// 5. Low-Profile Right-Angle USB-C Rear Recess (Closed-Corner Rear-Exit Tunnel)
// ============================================================================
// Set `usbc_down_relief = true` ONLY if routing a downward-exiting 90° cable
// (e.g. mounting flush under a shelf). Default `false` keeps the entire bottom-right
// corner 100% solid, monolithic, and light-sealed for rear-exiting 90° stand cables!
usbc_down_relief  = false;

// USB-C receptacle on PCB: X = pcb_usb_x (-41.3), Y = 0, Z = 5.35..8.61 (center Z = 6.98)
usbc_z_center     = z_pcb_back + 1.63;               // 6.98 mm
usbc_bay_h        = 13.80;                           // Clean rear-exit bay for 10.5-13.0 mm molded 90° plugs
usbc_front_stop_z = 2.60;                            // Front bezel keeps solid 2.60 mm unbroken front wall!
                                                     // Clearance from plug center (6.98) to 2.60 = 4.38 mm -> fits plugs up to 8.76 mm thick!
usbc_rear_in_x    = pcb_usb_x - usb_dir * 1.20;      // Extends slightly past PCB edge so plug bevel seats 100% flush
usbc_baffle_t     = 1.60;                            // Light-trap internal tunnel cheek wall thickness framing USB-C bay

// ============================================================================
// 6. Flush Rear 45° Sliding Dovetail Receiver & Floating Apple L-Stand
// ============================================================================
// Dovetail slides UP from bottom (-Y) and stops at Y = dove_y_top,
// so gravity locks the scorebug securely onto the stand!
dove_depth     = 1.80;    // Leaves 3.00 - 1.80 = 1.20 mm solid rear wall behind dovetail
dove_w_narrow  = 11.20;   // Opening width at rear surface (Z = case_d)
dove_w_wide    = dove_w_narrow + 2 * dove_depth; // 14.80 mm internal dovetail width (45° sides!)
dove_y_top     = 6.50;    // Blind stop above center (total engagement = 20.6 + 6.5 = 27.1 mm!)
dove_clr       = 0.20;    // Sliding fit clearance per side

// Minimal Floating L-Stand (Studio Display-inspired, prints UPRIGHT on flat foot with zero supports)
stand_w        = 22.00;   // Sleek narrow neck & foot width
stand_neck_t   = 3.60;    // Razor-slim rear neck thickness
stand_foot_t   = 3.00;    // Ultra-thin flat architectural foot
stand_lift     = 5.00;    // Lowest edge of display floats 5.0 mm off desk
stand_foot_aft = 28.00;   // Sleek rear foot depth behind rear neck
stand_chamfer  = 0.60;    // Crisp chamfer along stand top edge

// ============================================================================
// 7. Rear Micro-Vent & Discreet Bottom RST Pinhole
// ============================================================================
vent_x         = -usb_dir * 23.0;     // Directly behind ESP32-S3 SoC (clear of dovetail [-7.5..+7.5])
vent_y         = -btn_dir * 9.0;      // Upper half behind ESP32-S3
vent_len       = 17.0;
vent_h         = 1.60;

rst_pinhole_d  = 1.80;
rst_pinhole_z  = z_pcb_back + 1.50;   // 6.50 mm (cleanly inside back_shell bottom wall!)

// ============================================================================
// 8. Shared Geometry Primitives
// ============================================================================

// 2D rounded rectangle centered at (0, 0)
module rrect2d(w, h, r) {
    rc = min(r, min(w, h) / 2 - 0.01);
    offset(r = rc)
        square([w - 2 * rc, h - 2 * rc], center = true);
}

// 3D rounded prism from z0 to z1 with optional 45° bottom (z0) and top (z1) chamfers
module chamfered_rrect(w, h, r, z0, z1, ch_bot = 0, ch_top = 0) {
    dz = z1 - z0;
    assert(dz > ch_bot + ch_top, "chamfered_rrect height must exceed chamfers");
    translate([0, 0, z0])
    hull() {
        if (ch_bot > 0) {
            linear_extrude(height = 0.01)
                rrect2d(w - 2 * ch_bot, h - 2 * ch_bot, max(0.5, r - ch_bot));
            translate([0, 0, ch_bot])
                linear_extrude(height = 0.01)
                    rrect2d(w, h, r);
        } else {
            linear_extrude(height = 0.01)
                rrect2d(w, h, r);
        }
        if (ch_top > 0) {
            translate([0, 0, dz - ch_top - 0.01])
                linear_extrude(height = 0.01)
                    rrect2d(w, h, r);
            translate([0, 0, dz - 0.01])
                linear_extrude(height = 0.01)
                    rrect2d(w - 2 * ch_top, h - 2 * ch_top, max(0.5, r - ch_top));
        } else {
            translate([0, 0, dz - 0.01])
                linear_extrude(height = 0.01)
                    rrect2d(w, h, r);
        }
    }
}

// 2D stadium / pill slot centered at (0, 0)
module pill2d(len, h) {
    r = h / 2;
    hull() {
        translate([-(len/2 - r), 0]) circle(r = r);
        translate([ (len/2 - r), 0]) circle(r = r);
    }
}
