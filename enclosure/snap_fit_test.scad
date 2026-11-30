// ============================================================================
// Fast Fit Check Coupon (`snap_fit_test.stl`)
// Compact ~10-minute test print containing:
//   1. 15 mm slice of Front Bezel + Back Shell snap-fit joint (centered on snap tab)
//   2. 15 mm slice of Rear Dovetail Receiver + Stand Male Dovetail Tongue
// All pieces sit flat on Z = 0 in their exact final support-free print orientations!
// ============================================================================

include <params.scad>
use <front_bezel.scad>
use <back_shell.scad>

slice_w = 15.0;
tab_x   = snap_hdr_xs[0]; // +22.0 mm (clean snap tab on both top & bottom edges!)

// 1. Front bezel 15 mm snap-fit slice (face-down on Z = 0)
translate([-22, 0, 0])
intersection() {
    translate([-tab_x, 0, 0])
        front_bezel_body();
    translate([0, 0, 10])
        cube([slice_w, case_h + 4, 24], center = true);
}

// 2. Back shell 15 mm snap-fit slice (back-face-down on Z = 0)
translate([0, 0, 0])
intersection() {
    translate([-tab_x, 0, 0])
        back_shell_printable();
    translate([0, 0, 10])
        cube([slice_w, case_h + 4, 24], center = true);
}

// 3. Rear dovetail receiver 15 mm coupon (back-face-down on Z = 0)
translate([25, 6, 0])
intersection() {
    back_shell_printable();
    translate([0, 6, 5])
        cube([24, 15, 12], center = true);
}

// 4. Stand male dovetail tongue test coupon (upright on Z = 0)
translate([25, -12, 0]) {
    d_t   = dove_depth - 0.20;
    w_nar = dove_w_narrow - 2 * dove_clr;
    w_wid = w_nar + 2 * d_t;
    linear_extrude(height = 14.0)
        union() {
            translate([0, -2.0]) square([20.0, 4.0], center = true);
            polygon([
                [-w_nar / 2.0, 0.0],
                [ w_nar / 2.0, 0.0],
                [ w_wid / 2.0, d_t],
                [-w_wid / 2.0, d_t]
            ]);
        }
}
