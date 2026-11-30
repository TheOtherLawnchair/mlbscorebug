// ============================================================================
// Part 3: Ultra-Minimal Apple Studio Display-Inspired Floating L-Stand
// Exports both:
//   - stand_desk_15deg.stl  (tilt_deg = 15)
//   - stand_shelf_5deg.stl  (tilt_deg = 5)
// Print orientation: UPRIGHT ON FLAT ARCHITECTURAL FOOT (Z_print = 0 on build plate!)
//   -> Max overhang is only 15°/5° on the neck & 45° on the tiny 1.6 mm dovetail lead-in.
//   -> ZERO supports, glass-smooth flat bottom foot, razor-sharp XY dovetail walls!
// ============================================================================

include <params.scad>

tilt_deg = 15;

// Enclosure (y_e, z_e) -> World Desk (Y_up, Z_back) where Y_up = 0 is the desk surface
function enc_rot_y(ye, ze, th) = ye * cos(th) - ze * sin(th);
function enc_rot_z(ye, ze, th) = ye * sin(th) + ze * cos(th);

// Vertical lift raising the lowest rear corner of the tilted display `stand_lift` (5.0 mm) off desk
function case_lift_offset(th) = stand_lift - enc_rot_y(-case_h / 2.0, case_d, th);

function world_y(ye, ze, th) = enc_rot_y(ye, ze, th) + case_lift_offset(th);
function world_z(ye, ze, th) = enc_rot_z(ye, ze, th);

// Continuous machined-look 2D L-profile in World (Z_back, Y_up) plane
// Clean sweeping inner & outer fillets where the slim tapered neck meets the flat foot!
module stand_side_profile_2d(th) {
    y_top_e = dove_y_top - 0.25;
    y_bot_e = -case_h / 2.0;

    top_y = world_y(y_top_e, case_d, th);
    top_z = world_z(y_top_e, case_d, th);
    bot_y = world_y(y_bot_e, case_d, th);
    bot_z = world_z(y_bot_e, case_d, th);

    // Where the tilted rear face line hits the desk (Y = 0)
    s_desk = bot_y / cos(th);
    knee_z = bot_z - s_desk * sin(th);

    // Front of architectural foot tucked neatly behind the floating front edge (invisible from front!)
    front_bot_z = world_z(-case_h / 2.0, 0, th);
    foot_z_fwd  = front_bot_z + 6.5;
    foot_z_aft  = knee_z + stand_neck_t + stand_foot_aft;

    // Normal outward (+Z_back) unit vector perpendicular to tilted rear face
    nz =  cos(th);
    ny = -sin(th);

    // Tapered neck: 3.0 mm at top -> 3.6 mm at foot bend
    nt_top = 3.00;
    nt_bot = stand_neck_t;

    // Build smooth sweeping L-shape using 2D fillet (`offset(-r) offset(r)` on rear inner corner!)
    r_inner = 5.5;
    intersection() {
        union() {
            // Smooth filleted inner/rear sweep between neck and foot
            offset(r = -r_inner)
            offset(r =  r_inner)
            union() {
                // Flat horizontal architectural foot (slightly taller at bottom, trimmed cleanly at Y=0)
                polygon([
                    [foot_z_fwd, 0],
                    [foot_z_aft, 0],
                    [foot_z_aft, stand_foot_t],
                    [foot_z_fwd, stand_foot_t]
                ]);
                // Tapered tilted rear neck from desk up to top of dovetail
                polygon([
                    [knee_z,                  0],
                    [knee_z + nt_bot / nz,    0],
                    [top_z  + nt_top * nz,    top_y + nt_top * ny],
                    [top_z,                   top_y]
                ]);
            }
            // Keep crisp front & rear foot tips sharp (not rounded by r_inner)
            polygon([
                [foot_z_fwd, 0],
                [foot_z_fwd + 8.0, 0],
                [foot_z_fwd + 8.0, stand_foot_t],
                [foot_z_fwd + stand_chamfer, stand_foot_t],
                [foot_z_fwd, stand_foot_t - stand_chamfer]
            ]);
            polygon([
                [foot_z_aft - 8.0, 0],
                [foot_z_aft, 0],
                [foot_z_aft, stand_foot_t - stand_chamfer],
                [foot_z_aft - stand_chamfer, stand_foot_t],
                [foot_z_aft - 8.0, stand_foot_t]
            ]);
            // Keep crisp top of neck flush with dovetail stop
            polygon([
                [bot_z,                bot_y],
                [bot_z + nt_bot * nz,  bot_y + nt_bot * ny],
                [top_z + nt_top * nz,  top_y + nt_top * ny],
                [top_z,                top_y]
            ]);
        }
        // Clip strictly at desk surface Y >= 0 and front clearance plane
        translate([-50, 0]) square([160, 100]);
    }
}

// Build complete stand in WORLD DESK coordinates (X = width, Y = vertical up, Z = horizontal rear)
module stand_world(th = tilt_deg) {
    y_top_e = dove_y_top - 0.25;
    y_bot_e = -case_h / 2.0;

    difference() {
        union() {
            // 1. Continuous machined-look L-stand body extruded along X ∈ [-stand_w/2 .. +stand_w/2]
            //    Maps 2D (x2=Z_back, y2=Y_up) -> 3D (X, Y_up, Z_back) cleanly!
            rotate([0, -90, 0])
                linear_extrude(height = stand_w, center = true)
                    stand_side_profile_2d(th);

            // 2. Male 45° Sliding Dovetail Tongue protruding forward into back_shell!
            d_t     = dove_depth - 0.20;                 // 1.60 mm protrusion into rear wall
            w_nar   = dove_w_narrow - 2 * dove_clr;      // 10.80 mm at rear face
            w_wid   = w_nar + 2 * d_t;                   // 14.00 mm at dovetail inner face
            eng_len = y_top_e - y_bot_e;

            translate([0, case_lift_offset(th), 0])
            rotate([th, 0, 0])
            translate([0, y_bot_e, case_d]) {
                // Main dovetail tongue sliding up from y_bot_e + d_t to y_top_e
                translate([0, d_t, 0])
                rotate([-90, 0, 0])
                linear_extrude(height = eng_len - d_t)
                    polygon([
                        [-w_nar / 2.0, -0.25],
                        [ w_nar / 2.0, -0.25],
                        [ w_nar / 2.0,  0.00],
                        [ w_wid / 2.0,  d_t],
                        [-w_wid / 2.0,  d_t],
                        [-w_nar / 2.0,  0.00]
                    ]);

                // 45° self-supporting bottom lead-in wedge (zero overhang when printed upright on foot!)
                hull() {
                    translate([0, d_t, 0])
                    rotate([-90, 0, 0])
                    linear_extrude(height = 0.02)
                        polygon([
                            [-w_nar / 2.0, -0.25],
                            [ w_nar / 2.0, -0.25],
                            [ w_wid / 2.0,  d_t],
                            [-w_wid / 2.0,  d_t]
                        ]);
                    translate([0, 0, 0])
                    rotate([-90, 0, 0])
                    linear_extrude(height = 0.02)
                        polygon([
                            [-w_nar / 2.0, -0.25],
                            [ w_nar / 2.0, -0.25],
                            [ w_nar / 2.0,  0.02],
                            [-w_nar / 2.0,  0.02]
                        ]);
                }
            }
        }

        // Guarantee bottom desk surface Y = 0 is 100% razor-flat
        translate([0, -25, 0])
            cube([100, 50, 150], center = true);
    }
}

// Print orientation: map World Y_up -> Print +Z so the flat architectural foot rests dead-flat on Z = 0!
module stand_printable(th = tilt_deg) {
    rotate([90, 0, 0])
        stand_world(th);
}

stand_printable(tilt_deg);
