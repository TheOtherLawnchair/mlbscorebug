// ============================================================================
// Part 2: Rear Snap-Fit Shell (`back_shell.stl`)
// Print orientation: BACK-FACE-DOWN on Z = 0 (zero supports required!).
// - Continuous 4-sided stepped registration skirt (±0.12 mm fit -> ZERO X/Y play!)
// - 4x self-tensioning 45° wedge snap tabs (0.55 mm true radial engagement, low strain,
//   actively pulls parting seam dead-flush with zero gap!)
// - +0.25 mm board-depth clearance so LCD/M2 screw variance never props seam open
// - UNCHANGED flush 45° rear dovetail receiver & 13.40 mm depth (fits existing printed stand!)
// - Open-backed low-profile right-angle USB-C recess (rear-exit & down-exit plugs)
// ============================================================================

include <params.scad>

module back_shell_assembly() {
    // 1. Hollow outer shell body with all precision cutouts
    difference() {
        // Main rear shell outer box (Z = z_split .. case_d)
        chamfered_rrect(case_w, case_h, case_r, z_split, case_d,
                        ch_bot = seam_chamfer, ch_top = rear_chamfer);

        // Hollow interior cavity (Z = z_split - 0.1 .. z_board_back = 10.65)
        translate([0, 0, z_split - 0.1])
            linear_extrude(height = z_board_back - z_split + 0.1)
                rrect2d(case_w - 2 * wall_end_rf, case_h - 2 * wall_side_y,
                        max(1.2, case_r - wall_side_y));

        // Open-backed low-profile right-angle USB-C recess
        usbc_rear_recess();

        // Flush 45° rear sliding dovetail receiver (UNCHANGED — confirmed perfect stand fit!)
        rear_dovetail_cutout();

        // Subtle rear micro-vent pill directly behind ESP32-S3 SoC
        translate([vent_x, vent_y, z_board_back - 0.2])
            linear_extrude(height = rear_wall_z + 0.5)
                pill2d(vent_len, vent_h);

        // Discreet 1.8 mm RST pinhole on bottom/button edge aligned with RST tactile plunger
        translate([rst_x, pcb_btn_y + btn_dir * 4.5, rst_pinhole_z])
            rotate([90, 0, 0])
                cylinder(d = rst_pinhole_d, h = 10.0, center = true);

        // 4x Recessed M2 screw-head clearance wells at the 4 corner mounting holes (Z = 10.80 .. 11.75)
        // Prevents proud M2 pan-head screws on the factory acrylic backplate from ever tilting/pinching a corner!
        for (sx = [hole_usb_x, hole_rf_x]) {
            for (sy = [-hole_span_wid / 2.0, hole_span_wid / 2.0]) {
                translate([sx, sy, z_standoff_nom])
                    cylinder(d = 3.90, h = 1.00);
            }
        }

        // Lower half of discreet bottom seam pry notch (X = 0, Y = -case_h/2)
        translate([0, -case_h / 2.0, z_split])
            hull() {
                translate([0, 0, pry_h / 2.0])
                    cube([pry_w, 0.02, 0.02], center = true);
                translate([0, pry_depth, -0.02])
                    cube([pry_w, 0.02, 0.02], center = true);
                translate([0, 0, -0.02])
                    cube([pry_w, 0.02, 0.02], center = true);
            }
    }

    // 2. Stepped 4-sided perimeter registration skirt + 4x self-tensioning snap arms + standoff pads
    difference() {
        union() {
            // 2a. Continuous rigid 4-sided registration skirt (Z = reg_z_top = 4.35 .. z_split + 0.6)
            //     Locks X & Y tightly (±0.12 mm fit) on top, bottom, Wi-Fi end, AND USB-C upper/lower cheeks!
            registration_skirt();

            // 2b. 4x independent internal cantilever snap tabs rising from rear floor (Z = 10.65 -> 2.00)
            for (i = [0 : len(snap_hdr_xs) - 1]) {
                snap_arm_tab(snap_hdr_xs[i], -btn_dir, snap_hdr_ws[i]);
            }
            for (i = [0 : len(snap_btn_xs) - 1]) {
                snap_arm_tab(snap_btn_xs[i],  btn_dir, snap_btn_ws[i]);
            }

            // 2c. 4x Annular non-crushing corner standoff pads (Z = 10.85 .. 11.30 -> 0.10 mm gentle clearance
            //     behind nominal 10.75 mm standoff/acrylic plane, with Ø3.9 mm center M2 screw-head relief!)
            //     Holds PCB securely on front_bezel's Z=3.85 mm bare-FR4 shelf with ZERO force on the LCD glass!
            for (sx = [hole_usb_x, hole_rf_x]) {
                for (sy = [-hole_span_wid / 2.0, hole_span_wid / 2.0]) {
                    translate([sx, sy, z_standoff_nom + 0.10])
                        difference() {
                            cylinder(d1 = 7.0, d2 = 7.6, h = z_board_back - (z_standoff_nom + 0.10) + 0.15);
                            translate([0, 0, -0.1])
                                cylinder(d = 3.90, h = 1.2);
                        }
                }
            }

            // 2d. Enclosed USB-C rear-exit tunnel cheeks + CHG green LED light-baffle dam!
            //     Boxes in the rear-exit USB-C bay right up to 0.25 mm from the PCB edge (zero overhang!)
            //     so bright green light from the CHG LED (X=-39.7, Y=+9.0) cannot escape out the USB-C port!
            usbc_light_baffle();
        }

        // Keep USB-C bay, dovetail, screw-head wells, and internal board/switch zone 100% clear!
        usbc_rear_recess();
        rear_dovetail_cutout();
        for (sx = [hole_usb_x, hole_rf_x]) {
            for (sy = [-hole_span_wid / 2.0, hole_span_wid / 2.0]) {
                translate([sx, sy, z_standoff_nom - 0.05])
                    cylinder(d = 3.90, h = 1.05);
            }
        }
    }
}

// Continuous rigid 4-sided male perimeter alignment skirt (0.12 mm locating fit into front_bezel rabbet!)
// Notched cleanly around the 4 snap arms (so cantilevers flex freely) and around SWITCH/BOOT/RST!
module registration_skirt() {
    outer_w = case_w - 2 * (wall_end_rf + reg_clr);
    outer_h = case_h - 2 * (wall_side_y + reg_clr);
    outer_r = max(1.2, case_r - wall_side_y - reg_clr);
    inner_w = outer_w - 2 * reg_lip_thick;
    inner_h = outer_h - 2 * reg_lip_thick;
    inner_r = max(0.8, outer_r - reg_lip_thick);

    difference() {
        // Stepped perimeter ring rising from z_split + 0.8 up into front_bezel (reg_z_top = 4.35)
        // with a crisp 0.40 mm 45° lead-in chamfer at Z = 4.35 .. 4.75 for effortless alignment!
        union() {
            // Anchor ring bridging smoothly onto back_shell's inner wall (Z = z_split .. z_split + 1.0)
            // Uses a 45° self-supporting internal ledge (prints clean upside-down on back_shell!)
            translate([0, 0, z_split])
            hull() {
                linear_extrude(height = 0.02)
                    rrect2d(case_w - 2 * wall_end_rf + 0.6, case_h - 2 * wall_side_y + 0.6,
                            max(1.2, case_r - wall_side_y));
                translate([0, 0, reg_lip_thick])
                    linear_extrude(height = 0.02)
                        rrect2d(case_w - 2 * wall_end_rf + 0.6, case_h - 2 * wall_side_y + 0.6,
                                max(1.2, case_r - wall_side_y));
            }
            // Male registration skirt projecting into front_bezel (Z = reg_z_top .. z_split)
            chamfered_rrect(outer_w, outer_h, outer_r, reg_z_top, z_split + 0.1,
                            ch_bot = 0.40, ch_top = 0.0);
        }

        // Hollow center of skirt — tapers cleanly at 45° inside back_shell (zero overhang when printed!)
        translate([0, 0, reg_z_top - 0.5])
            linear_extrude(height = (z_split - reg_z_top) + 0.55)
                rrect2d(inner_w, inner_h, inner_r);
        translate([0, 0, z_split])
            hull() {
                linear_extrude(height = 0.02)
                    rrect2d(inner_w, inner_h, inner_r);
                translate([0, 0, reg_lip_thick + 0.1])
                    linear_extrude(height = 0.02)
                        rrect2d(case_w - 2 * wall_end_rf - 0.1, case_h - 2 * wall_side_y - 0.1,
                                max(1.2, case_r - wall_side_y));
            }

        // Clear generous 1.4 mm relief pockets around all 4 snap arms so arms flex completely independently!
        for (i = [0 : len(snap_hdr_xs) - 1]) {
            translate([snap_hdr_xs[i], -btn_dir * (case_h / 2.0 - 2.0), z_split - 0.5])
                cube([snap_hdr_ws[i] + 2.8, 6.0, 5.0], center = true);
        }
        for (i = [0 : len(snap_btn_xs) - 1]) {
            translate([snap_btn_xs[i],  btn_dir * (case_h / 2.0 - 2.0), z_split - 0.5])
                cube([snap_btn_ws[i] + 2.8, 6.0, 5.0], center = true);
        }

        // Clear SWITCH / BOOT / RST edge cleanly so skirt NEVER touches protruding switch or buttons!
        btn_clr_x0 = rst_x - usb_dir * 3.5;
        btn_clr_x1 = switch_x + usb_dir * 8.2;
        translate([(btn_clr_x0 + btn_clr_x1) / 2.0, pcb_btn_y + btn_dir * 1.6, z_split - 0.5])
            cube([abs(btn_clr_x1 - btn_clr_x0), 5.2, 5.0], center = true);

        // Clear PCB footprint completely (safety guarantee: zero collision with board edges!)
        translate([board_cx, board_cy, z_pcb_front - 0.2])
            linear_extrude(height = z_split + 2.0)
                rrect2d(pcb_len + 2 * tol_pcb, pcb_wid + 2 * tol_pcb, 1.5);
    }
}

// Single internal cantilever snap arm + 45° self-supporting wedge hook barb
module snap_arm_tab(cx, side_y, w) {
    arm_z_root = z_board_back + 0.4;
    arm_y_mid  = (snap_arm_y_in + snap_arm_y_out) / 2.0;

    // Flexible cantilever beam anchored solidly to rear shell floor (Z = 10.65 -> 2.00)
    translate([cx, side_y * arm_y_mid, (snap_z_tip + arm_z_root) / 2.0])
        cube([w, snap_arm_thick, arm_z_root - snap_z_tip], center = true);

    // 45° self-supporting underside wedge ramp (Z = 4.02 -> 3.35) + 45° lead-in chamfer (Z = 2.67 -> 2.00)
    // True radial overhang = 0.55 mm past front bezel inner wall (19.00 mm -> 19.55 mm)
    hull() {
        translate([cx, side_y * (snap_arm_y_out - 0.1), (snap_z_tip + snap_z_ramp1) / 2.0])
            cube([w, 0.2, snap_z_ramp1 - snap_z_tip], center = true);
        translate([cx, side_y * (snap_arm_y_out + snap_barb_out), (snap_z_barb0 + snap_z_barb1) / 2.0])
            cube([w, 0.02, snap_z_barb1 - snap_z_barb0], center = true);
    }
}

// Support-free light-trap tunnel walls framing the USB-C rear-exit bay + CHG green LED rear light dam.
// All features rise vertically off the rear shell floor (zero overhang when printed back-face-down!)
// and stay strictly clear of the PCB, factory clear acrylic backplate, and 90° rear-exit USB-C plug.
module usbc_light_baffle() {
    x_outer = usb_dir * (case_w / 2.0 - wall_end_rf + 0.6); // Anchored solidly into outer right shell wall
    x_inner = pcb_usb_x + usb_dir * 0.28;                   // Stops 0.28 mm strictly outside PCB & acrylic edge!
    cx_chk  = (x_outer + x_inner) / 2.0;
    xw_chk  = abs(x_outer - x_inner);

    // 1. Full-depth upper & lower USB-C tunnel cheek walls (Z = reg_z_top + 0.15 = 4.75 .. z_board_back + 0.6)
    //    Overlaps 1.05 mm across the Z=5.80 parting seam inside front_bezel's hollow rabbet like a camera
    //    light-trap, sealing the gap between outer shell and PCB/acrylic edge right beside the USB-C port!
    x_outer_trap = usb_dir * (case_w / 2.0 - wall_end_rf - reg_clr); // -43.08 (clears front_bezel rabbet wall!)
    cx_trap      = (x_outer_trap + x_inner) / 2.0;
    xw_trap      = abs(x_outer_trap - x_inner);
    z_trap_top   = reg_z_top + 0.15; // 4.75 mm (0.25 mm clear of front_bezel 4.50 mm rabbet floor!)

    for (sy = [-1, 1]) {
        if (!usbc_down_relief || sy == 1) {
            cy_chk = sy * (usbc_bay_h / 2.0 + usbc_baffle_t / 2.0);
            // Outer base anchored solidly into back_shell's right wall (Z = z_split .. z_board_back + 0.6)
            translate([cx_chk, cy_chk, (z_split + z_board_back + 0.6) / 2.0])
                cube([xw_chk, usbc_baffle_t, (z_board_back + 0.6) - z_split], center = true);
            // Overlapping light-trap tongue projecting into front_bezel rabbet (Z = 4.75 .. z_split + 0.2)
            translate([cx_trap, cy_chk, (z_trap_top + z_split + 0.2) / 2.0])
                cube([xw_trap, usbc_baffle_t, (z_split + 0.2) - z_trap_top], center = true);
        }
    }

    // 2. CHG LED side baffle flange along the header-side (+Y when CCW) cheek (Y = +6.90 .. +14.80)
    //    Blocks direct sideways line-of-sight from the CHG LED (X=-39.7, Y=+9.0) into the USB-C bay
    //    and overlaps across the Z=5.80 parting seam while staying strictly outside the PCB & acrylic!
    chg_side = -btn_dir; // +1 (TOP-RIGHT when viewing front, beside USB-C & header edge)
    y_flange_0 = chg_side * (usbc_bay_h / 2.0);
    y_flange_1 = chg_side * (hole_span_wid / 2.0 + 1.2);
    translate([cx_chk, (y_flange_0 + y_flange_1) / 2.0, (z_split + z_board_back + 0.6) / 2.0])
        cube([xw_chk, abs(y_flange_1 - y_flange_0), (z_board_back + 0.6) - z_split], center = true);
    translate([cx_trap, (y_flange_0 + y_flange_1) / 2.0, (z_trap_top + z_split + 0.2) / 2.0])
        cube([xw_trap, abs(y_flange_1 - y_flange_0), (z_split + 0.2) - z_trap_top], center = true);

    // 3. Rear light-trap dam behind the CHG LED zone (Z = z_standoff_nom + 0.10 = 10.85 .. z_board_back + 0.2)
    //    Seals the 0.35 mm rear cavity gap behind the acrylic plate around the CHG LED so green glow
    //    cannot bounce sideways into the USB-C bay or down the rear cavity toward the ESP32 vent!
    z_dam0 = z_standoff_nom + 0.10; // 10.85 mm (same non-crushing plane as corner standoff rings!)
    z_dam1 = z_board_back + 0.25;   // Anchored into rear wall floor
    // Horizontal dam strip separating CHG LED (+Y) from USB-C bay (Y = 0) along X = -41.58 .. -34.0
    x_dam_in = pcb_usb_x - usb_dir * 7.3; // -34.0 mm (just past CHG LED & inductor)
    translate([(x_inner + x_dam_in) / 2.0, chg_side * (usbc_bay_h / 2.0 + 0.8), (z_dam0 + z_dam1) / 2.0])
        cube([abs(x_inner - x_dam_in), 1.6, z_dam1 - z_dam0], center = true);
    // Vertical dam strip at X = -34.0 closing off the CHG LED corner toward the center ESP32 vent
    translate([x_dam_in, chg_side * (usbc_bay_h / 2.0 + 4.4), (z_dam0 + z_dam1) / 2.0])
        cube([1.6, 8.8, z_dam1 - z_dam0], center = true);
}

// Open-backed low-profile right-angle USB-C rear recess (rear-exit default; optional down-exit via usbc_down_relief)
module usbc_rear_recess() {
    x_in  = usbc_rear_in_x;
    x_out = usb_dir * (case_w / 2.0 + 2.0);
    cx    = (x_in + x_out) / 2.0;
    xw    = abs(x_out - x_in);

    // 1. Primary open-backed USB-C plug bay (13.8 mm tall, cuts cleanly past reg_z_top all the way to rear)
    translate([cx, 0, reg_z_top - 1.0])
        linear_extrude(height = case_d - reg_z_top + 2.0)
            rrect2d(xw, usbc_bay_h, 2.2);

    // 2. Subtle chamfered lead-in on rear opening
    translate([cx, 0, case_d - 0.80])
        hull() {
            linear_extrude(height = 0.01)
                rrect2d(xw, usbc_bay_h, 2.2);
            translate([0, 0, 0.90])
                linear_extrude(height = 0.01)
                    rrect2d(xw + 1.4, usbc_bay_h + 1.4, 2.6);
        }

    // 3. Optional lower-right corner relief (ONLY when `usbc_down_relief = true` for downward-exiting cables!)
    //    Default `false` keeps the entire bottom-right corner 100% closed, solid & monolithic!
    if (usbc_down_relief) {
        x_drop_in = pcb_usb_x + usb_dir * 0.30;
        cx_drop   = (x_drop_in + x_out) / 2.0;
        xw_drop   = abs(x_out - x_drop_in);
        y_drop_0  = 0.0;
        y_drop_1  = -case_h / 2.0 - 2.0;
        cy_drop   = (y_drop_0 + y_drop_1) / 2.0;
        yh_drop   = abs(y_drop_1 - y_drop_0);
        translate([cx_drop, cy_drop, reg_z_top - 1.0])
            linear_extrude(height = case_d - reg_z_top + 2.0)
                square([xw_drop, yh_drop], center = true);
    }
}

// Flush 45° rear sliding dovetail receiver (UNCHANGED — confirmed perfect stand fit!)
module rear_dovetail_cutout() {
    y_bot = -case_h / 2.0 - 1.0;
    y_len = dove_y_top - y_bot;
    z_out = case_d + 0.1;
    z_in  = case_d - dove_depth;

    translate([0, y_bot, 0])
    rotate([-90, 0, 0])
    linear_extrude(height = y_len)
        polygon([
            [-dove_w_narrow / 2.0, -z_out],
            [ dove_w_narrow / 2.0, -z_out],
            [ dove_w_narrow / 2.0, -case_d],
            [ dove_w_wide   / 2.0, -z_in],
            [-dove_w_wide   / 2.0, -z_in],
            [-dove_w_narrow / 2.0, -case_d]
        ]);

    translate([0, -case_h / 2.0, case_d - dove_depth / 2.0])
        hull() {
            translate([0, 0.5, 0]) cube([dove_w_wide, 0.02, dove_depth], center = true);
            translate([0, -0.2, 0]) cube([dove_w_wide + 1.0, 0.02, dove_depth + 0.4], center = true);
        }
}

// Print orientation helper: flip back_shell back-face-down onto Z = 0!
module back_shell_printable() {
    translate([0, 0, case_d])
        rotate([180, 0, 0])
            back_shell_assembly();
}

back_shell_printable();
