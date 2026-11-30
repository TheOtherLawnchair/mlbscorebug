// ============================================================================
// Part 1: Front Bezel (`front_bezel.stl`)
// Print orientation: FACE-DOWN on Z = 0 (zero supports required!).
// - Optically centered 68.35 x 27.10 mm screen aperture with 45° internal bevel
// - UNCHANGED stepped LCD (76.60 x 31.20) & PCB (78.85 x 33.35) registration pockets
// - Precision stepped perimeter rabbet receiving back_shell's alignment skirt (zero X/Y play!)
// - 4x self-supporting 45° wedge-preload snap-catch ledges (pulls parting seam dead-flush!)
// - Unbroken continuous front perimeter on USB-C end (2.60 mm solid front lip)
// ============================================================================

include <params.scad>

module front_bezel_body() {
    difference() {
        // 1. Solid outer monolithic bezel shell (Z = 0.00 .. z_split = 5.60)
        //    0.8 mm 45° front micro-chamfer + 0.4 mm 45° mating shadow-gap chamfer
        chamfered_rrect(case_w, case_h, case_r, 0, z_split,
                        ch_bot = front_chamfer, ch_top = seam_chamfer);

        // 2. Precision optically centered screen aperture (Z = -0.1 .. front_lip_z)
        //    0.50 mm knife-edge front opening + 0.60 mm 45° rear flare (zero shadow!)
        translate([0, 0, -0.1])
            linear_extrude(height = aperture_flat + 0.12)
                rrect2d(aperture_w, aperture_h, aperture_r);
        translate([0, 0, aperture_flat])
            hull() {
                linear_extrude(height = 0.01)
                    rrect2d(aperture_w, aperture_h, aperture_r);
                translate([0, 0, aperture_bevel + 0.05])
                    linear_extrude(height = 0.01)
                        rrect2d(aperture_w + 2 * (aperture_bevel + 0.05),
                                aperture_h + 2 * (aperture_bevel + 0.05),
                                aperture_r + aperture_bevel);
            }

        // 3. Stepped internal pocket for LCD module (Z = z_glass .. z_split + 0.2)
        //    Preserved identically — confirmed perfect fit on printed hardware!
        translate([board_cx, board_cy, z_glass])
            linear_extrude(height = z_split - z_glass + 0.2)
                rrect2d(lcd_len + 2 * tol_pcb, lcd_wid + 2 * tol_pcb, 0.8);

        // 4a. PCB footprint pocket (exact PCB registration at Z = z_pcb_front - 0.10 .. z_split + 0.2)
        translate([board_cx, board_cy, z_pcb_front - 0.10])
            linear_extrude(height = z_split - (z_pcb_front - 0.10) + 0.2)
                rrect2d(pcb_len + 2 * tol_pcb, pcb_wid + 2 * tol_pcb, 1.5);

        // 4b. Precision female rabbet step around perimeter (Z = reg_z_top - 0.15 .. z_split + 0.2)
        //     Receives back_shell's continuous 4-sided alignment skirt with ±0.12 mm fit!
        //     Keeps solid wall_side_y (1.60 mm) on top/bottom & wall_end_rf (1.80 mm) on ends.
        //     Note: PCB is already seated rigidly below reg_z_top (Z = 3.40 .. 4.20) in pocket 4a!
        translate([0, 0, reg_z_top - 0.15])
            linear_extrude(height = z_split - (reg_z_top - 0.15) + 0.2)
                rrect2d(case_w - 2 * wall_end_rf, case_h - 2 * wall_side_y,
                        max(1.2, case_r - wall_side_y));

        // 4c. Internal RF air cavity on Wi-Fi end (keeps wall_end_rf = 1.80 mm clean!)
        rf_cav_x0 = -usb_dir * (case_w / 2.0 - wall_end_rf);
        rf_cav_x1 = pcb_rf_x;
        rf_cav_cx = (rf_cav_x0 + rf_cav_x1) / 2.0;
        rf_cav_w  = abs(rf_cav_x1 - rf_cav_x0) + 1.0;
        translate([rf_cav_cx, 0, z_pcb_front])
            linear_extrude(height = z_split - z_pcb_front + 0.2)
                rrect2d(rf_cav_w, case_h - 2 * wall_side_y - 2.0, 2.0);

        // 4d. Internal clearance pocket along SWITCH / BOOT / RST edge (Y = pcb_btn_y)
        btn_cav_x0 = rst_x - usb_dir * 3.5;
        btn_cav_x1 = switch_x + usb_dir * 5.8;
        btn_cav_cx = (btn_cav_x0 + btn_cav_x1) / 2.0;
        btn_cav_w  = abs(btn_cav_x1 - btn_cav_x0);
        btn_cav_y  = pcb_btn_y + btn_dir * 1.25;
        translate([btn_cav_cx, btn_cav_y, z_pcb_front])
            linear_extrude(height = z_split - z_pcb_front + 0.2)
                square([btn_cav_w, 3.2], center = true);

        // 5. Internal snap-arm clearance slots + 45° self-supporting wedge catch ledges
        for (i = [0 : len(snap_hdr_xs) - 1]) {
            snap_catch_cutout(snap_hdr_xs[i], -btn_dir, snap_hdr_ws[i]);
        }
        for (i = [0 : len(snap_btn_xs) - 1]) {
            snap_catch_cutout(snap_btn_xs[i],  btn_dir, snap_btn_ws[i]);
        }

        // 6. Rear USB-C recess clearance in front bezel (ONLY behind Z = usbc_front_stop_z = 2.60!)
        usbc_bezel_relief();

        // 7. Upper half of discreet bottom seam pry notch (X = 0, Y = -case_h/2)
        translate([0, -case_h / 2.0, z_split])
            hull() {
                translate([0, 0, -pry_h / 2.0])
                    cube([pry_w, 0.02, 0.02], center = true);
                translate([0, pry_depth, 0.02])
                    cube([pry_w, 0.02, 0.02], center = true);
                translate([0, 0, 0.02])
                    cube([pry_w, 0.02, 0.02], center = true);
            }
    }
}

// Self-supporting 45° snap-arm channel & recessed wedge-preload barb catch inside front bezel wall
module snap_catch_cutout(cx, side_y, w) {
    slot_w = w + 0.50; // Crisp 0.25 mm lateral clearance per side (tighter than old 0.40 mm)
    y_in   = pcb_wid / 2.0 - 0.5;
    y_wall = case_h / 2.0 - wall_side_y; // 19.00 mm (inner face of outer bezel wall)

    // Vertical clearance pocket down to Z = snap_z_tip - 0.25 (1.75 mm) so arm never bottoms out
    y_chan_mid = (y_in + y_wall) / 2.0;
    y_chan_h   = (y_wall - y_in);
    translate([cx, side_y * y_chan_mid, snap_z_tip - 0.25])
        linear_extrude(height = z_split - (snap_z_tip - 0.25) + 0.2)
            square([slot_w, y_chan_h], center = true);

    // 45° self-supporting recessed catch pocket (depth = 0.70 mm into outer wall, 0.90 mm outer skin)
    // Upper roof slopes 45° inward from Z = catch_z1 (3.30) -> 4.00 mm:
    //   - 100% support-free when printed face-down on Z = 0
    //   - 0.05 mm wedge preload against barb ramp pulls parting seam tight!
    hull() {
        translate([cx, side_y * (y_wall - 0.1), (catch_z0 - catch_depth + catch_z1 + catch_depth) / 2.0])
            cube([slot_w, 0.2, (catch_z1 - catch_z0) + 2 * catch_depth], center = true);
        translate([cx, side_y * (y_wall + catch_depth), (catch_z0 + catch_z1) / 2.0])
            cube([slot_w, 0.02, catch_z1 - catch_z0], center = true);
    }
}

// Relief on the rear side of the front bezel's USB-C end wall (ONLY Z >= 2.60 mm)
module usbc_bezel_relief() {
    dz    = z_split - usbc_front_stop_z + 0.25;
    x_in  = usbc_rear_in_x;
    x_out = usb_dir * (case_w / 2.0 + 1.0);
    cx    = (x_in + x_out) / 2.0;
    xw    = abs(x_out - x_in);

    translate([cx, 0, usbc_front_stop_z])
    hull() {
        translate([0, 0, 0])
            cube([xw, usbc_bay_h, 0.02], center = true);
        translate([0, 0, dz])
            cube([xw, usbc_bay_h + 2.0, 0.02], center = true);
    }

    // Rear-edge cable relief (Z = 4.60 .. z_split) outside PCB edge for downward-exiting 90° cables
    x_dn_in = pcb_usb_x + usb_dir * 0.30;
    cx_dn   = (x_dn_in + x_out) / 2.0;
    xw_dn   = abs(x_out - x_dn_in);
    translate([cx_dn, -case_h / 4.0 - 1.0, z_split - 1.0])
        linear_extrude(height = 1.25)
            square([xw_dn, case_h / 2.0 + 2.0], center = true);
}

front_bezel_body();
