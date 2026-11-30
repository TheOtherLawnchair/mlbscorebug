// ============================================================================
// Complete Assembly, Ghost Hardware Model & Clearance Verification
// Modes:
//   "assembled"           — Full scorebug on 15° desk stand + seated low-profile 90° USB-C plug
//   "exploded"            — Exploded architectural view showing every layer & feature
//   "section_usb"         — Horizontal cross-section through Y=0 (USB-C plug, PCB, LCD, dovetail!)
//   "section_snap"        — Vertical cross-section through snap tab (top/bottom snaps + LCD lip!)
//   "check_collision_usb" — Boolean intersection test: USB-C plug vs enclosure (MUST BE EMPTY!)
//   "check_collision_board" — Boolean intersection test: board/LCD/PCB/switches vs enclosure (MUST BE EMPTY!)
// ============================================================================

include <params.scad>
use <front_bezel.scad>
use <back_shell.scad>
use <stand.scad>

mode           = "assembled";
view_tilt_deg  = 15;
usbc_exit_down = false;

// ----------------------------------------------------------------------------
// Ghost Hardware Model: Waveshare ESP32-S3-LCD-3.16 (exact mechanical drawing)
// ----------------------------------------------------------------------------
module ghost_waveshare_physical() {
    // 1. LCD module outer glass + metal frame (76.60 x 31.20 x 2.40 mm)
    color([0.10, 0.11, 0.13])
    translate([board_cx, board_cy, z_glass])
        linear_extrude(height = lcd_thick)
            rrect2d(lcd_len, lcd_wid, 0.6);

    // 2. Blue Waveshare PCB (78.85 x 33.35 x 1.50 mm)
    color([0.11, 0.30, 0.58])
    translate([board_cx, board_cy, z_pcb_front])
        linear_extrude(height = pcb_thick)
            rrect2d(pcb_len, pcb_wid, 1.4);

    // 3. 4x brass corner standoffs extending to 9.30 mm plane (Z = 10.40)
    color([0.82, 0.68, 0.28])
    for (sx = [hole_usb_x, hole_rf_x]) {
        for (sy = [-hole_span_wid / 2.0, hole_span_wid / 2.0]) {
            translate([sx, sy, z_pcb_back])
                cylinder(d = 4.6, h = board_total_depth - board_pcb_back_z);
        }
    }

    // 4. USB-C Receptacle (centered on USB-C edge, Z = 5.00..8.26)
    color([0.78, 0.78, 0.80])
    translate([pcb_usb_x - usb_dir * 3.75, 0, usbc_z_center])
        cube([7.5, 9.0, 3.26], center = true);

    // 5. Slide Power SWITCH (protruding ~1.8 mm on button edge)
    color([0.15, 0.15, 0.17]) {
        translate([switch_x, pcb_btn_y - btn_dir * 1.6, z_pcb_back + 1.6])
            cube([8.2, 3.4, 3.2], center = true);
        // Actuator nub in ON position (pushed toward USB-C end)
        translate([switch_x + usb_dir * 1.4, pcb_btn_y + btn_dir * 0.9, z_pcb_back + 1.6])
            cube([2.2, 2.0, 2.2], center = true);
    }

    // 6. BOOT & RST tactile buttons
    color([0.85, 0.85, 0.87]) {
        translate([boot_x, pcb_btn_y - btn_dir * 1.2, z_pcb_back + 1.4])
            cube([3.4, 3.2, 2.8], center = true);
        translate([rst_x,  pcb_btn_y - btn_dir * 1.2, z_pcb_back + 1.4])
            cube([3.4, 3.2, 2.8], center = true);
    }

    // 7. microSD Card Slot, ESP32-S3 SoC & Red Wi-Fi Chip Antenna
    color([0.72, 0.73, 0.76])
    translate([board_cx - usb_dir * 13.0, pcb_btn_y - btn_dir * 9.0, z_pcb_back + 1.2])
        cube([15.0, 14.5, 2.4], center = true);
    color([0.16, 0.16, 0.18])
    translate([board_cx - usb_dir * 25.0, pcb_hdr_y + btn_dir * 10.5, z_pcb_back + 0.6])
        cube([7.2, 7.2, 1.2], center = true);
    color([0.78, 0.16, 0.16])
    translate([pcb_rf_x + usb_dir * 1.4, pcb_hdr_y + btn_dir * 13.5, z_pcb_back + 0.7])
        cube([2.0, 5.2, 1.4], center = true);
}

module ghost_waveshare_board() {
    ghost_waveshare_physical();
    // Visual-only active display area (67.65 x 26.40 mm — dead centered at X=0, Y=0!)
    color([0.05, 0.48, 0.96])
    translate([0, 0, z_glass - 0.04])
        linear_extrude(height = 0.08)
            square([active_len, active_wid], center = true);
    // Visual-only brown flex/COF strip at the 6.35 mm USB-C end of the LCD
    color([0.72, 0.44, 0.18])
    translate([board_cx + usb_dir * (lcd_len/2.0 - 2.2), 0, z_glass + 0.1])
        cube([3.2, 24.0, 0.3], center = true);
}

// ----------------------------------------------------------------------------
// Mock Low-Profile 90° Right-Angle USB-C Plug + Cable
// Models a sleek low-profile FPC / ultra-compact 90° plug (protrudes 3.5 mm past PCB
// behind the 3.7 mm unbroken front bezel!) — also tests standard 6.8 mm molded plugs!
// ----------------------------------------------------------------------------
module mock_right_angle_usbc(exit_down = false, compact_fpc = false) {
    body_len = compact_fpc ? 3.5 : 6.4;
    // Metal plug tongue seated flush into USB-C receptacle
    color([0.82, 0.82, 0.85])
    translate([pcb_usb_x - usb_dir * 3.0, 0, usbc_z_center])
        cube([6.4, 8.2, 2.4], center = true);

    color([0.22, 0.22, 0.24])
    if (!exit_down) {
        // Rear-exit 90° plug (bends straight out +Z behind the enclosure!)
        translate([pcb_usb_x + usb_dir * (body_len / 2.0 + 0.1), 0, usbc_z_center])
            cube([body_len, 11.8, 6.2], center = true);
        // Rearward cable strain relief exiting +Z
        translate([pcb_usb_x + usb_dir * (body_len / 2.0 + 0.2), 0, usbc_z_center + 3.0])
            cylinder(d = 4.2, h = 16.0);
    } else {
        // Downward-exit 90° plug (bends cleanly down -Y along open lower-rear relief!)
        translate([pcb_usb_x + usb_dir * (body_len / 2.0 + 0.3), -1.0, usbc_z_center + 0.6])
            cube([body_len, 13.0, 6.2], center = true);
        translate([pcb_usb_x + usb_dir * (body_len / 2.0 + 0.3), -7.5, usbc_z_center + 0.6])
            rotate([90, 0, 0])
                cylinder(d = 4.2, h = 18.0);
    }
}

module mounted_assembly(th = view_tilt_deg) {
    color([0.16, 0.16, 0.18])
        stand_world(th);

    translate([0, case_lift_offset(th), 0])
    rotate([th, 0, 0]) {
        color([0.14, 0.14, 0.16]) front_bezel_body();
        color([0.21, 0.21, 0.24]) back_shell_assembly();
        ghost_waveshare_board();
        mock_right_angle_usbc(usbc_exit_down, true); // Show tucked ultra-compact 90° USB-C plug
    }
}

// ============================================================================
// Mode Dispatcher
// ============================================================================
if (mode == "assembled") {
    // Rotate World Y_up -> OpenSCAD Z_up (and Z_back -> -Y, so FRONT screen faces +Y!)
    rotate([90, 0, 0])
        mounted_assembly(view_tilt_deg);

} else if (mode == "exploded") {
    rotate([90, 0, 0]) {
        translate([0, case_lift_offset(view_tilt_deg), 0])
        rotate([view_tilt_deg, 0, 0]) {
            translate([0, 0, -28]) color([0.14, 0.14, 0.16]) front_bezel_body();
            translate([0, 0,  -8]) ghost_waveshare_board();
            translate([0, 0,  14]) color([0.22, 0.22, 0.25]) back_shell_assembly();
            translate([usb_dir * 16, 0, 14]) mock_right_angle_usbc(false, true);
        }
        translate([0, -10, 44]) color([0.18, 0.18, 0.20]) stand_world(view_tilt_deg);
    }

} else if (mode == "section_usb") {
    // Horizontal cutaway through Y = 0 (exposes lower half Y <= 0 cleanly from +Y!)
    difference() {
        union() {
            color([0.14, 0.14, 0.16]) front_bezel_body();
            color([0.26, 0.26, 0.30]) back_shell_assembly();
            ghost_waveshare_board();
            mock_right_angle_usbc(false, true);
        }
        translate([0, 50, 0]) cube([200, 100, 100], center = true);
    }

} else if (mode == "section_snap") {
    // Vertical cutaway right through snap tab X = snap_hdr_xs[0] (+22 mm)
    difference() {
        union() {
            color([0.14, 0.14, 0.16]) front_bezel_body();
            color([0.26, 0.26, 0.30]) back_shell_assembly();
            ghost_waveshare_board();
        }
        translate([snap_hdr_xs[0] + 50, 0, 0]) cube([100, 100, 100], center = true);
    }

} else if (mode == "check_collision_usb") {
    // Test FULL-SIZE molded 6.4 mm 90° USB-C plug (worst case!) against both shells -> MUST BE EMPTY!
    intersection() {
        union() {
            front_bezel_body();
            back_shell_assembly();
        }
        difference() {
            mock_right_angle_usbc(usbc_exit_down, false);
            translate([pcb_usb_x - usb_dir * 3.5, 0, usbc_z_center])
                cube([7.5, 9.2, 3.6], center = true);
        }
    }

} else if (mode == "check_collision_board") {
    // Test physical LCD + PCB + brass standoffs + SWITCH/BOOT/RST + headers against both shells -> MUST BE EMPTY!
    // Translates test volume by +0.02 mm along Z (away from the exact Z=z_pcb_front seating plane) to catch any true penetration.
    intersection() {
        union() {
            front_bezel_body();
            back_shell_assembly();
        }
        translate([0, 0, 0.02])
            ghost_waveshare_physical();
    }

} else if (mode == "check_collision_shells") {
    // Test front_bezel vs back_shell mating interference (excluding intentional 0.05 mm snap-ramp preload)
    intersection() {
        front_bezel_body();
        back_shell_assembly();
    }

} else if (mode == "check_glass_clearance") {
    // STRICT ZERO-PINCH PROOF:
    // Verifies a +0.25 mm protective halo around ALL 4 sides/corners of the sharp rectangular LCD glass
    // AND a 0.30 mm air-gap zone directly in front of the glass (Z = 1.15 .. 1.45) has ZERO intersection
    // with either front_bezel or back_shell! MUST BE 100% EMPTY!
    intersection() {
        union() {
            front_bezel_body();
            back_shell_assembly();
        }
        union() {
            // Sharp rectangular LCD glass + 0.25 mm radial tolerance envelope (Z = 1.15 .. 3.80)
            translate([board_cx, board_cy, front_lip_z + 0.05])
                linear_extrude(height = z_pcb_front - (front_lip_z + 0.05) - 0.05)
                    square([lcd_len + 0.50, lcd_wid + 0.50], center = true);
        }
    }
}
