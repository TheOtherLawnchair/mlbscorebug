#include "mlb_teams.h"
#include <string.h>

// Complete 30-team MLB lookup + TeamTheme table.
// Every team pairs its signature takeover_bg with guaranteed high-contrast foreground & subtext tokens:
// - Stark white / orange / gold / light-blue backgrounds -> #000000 fg, #52525B or #18181B sub
// - Rich crimson / royal blue / green / teal / purple -> #FFFFFF fg, #CBD5E1 sub
static const MlbTeamInfo kTeams[] = {
    // AL East (201)
    {147, "NYY", "NEW YORK YANKEES",      "YANKEES",   103, 201, "ALE", "AL EAST",    0xFFFFFF, "YES",
        {0xFFFFFF, 0xFFFFFF, 0x000000, 0x52525B, "YANKEES WIN"}},
    {111, "BOS", "BOSTON RED SOX",        "RED SOX",   103, 201, "ALE", "AL EAST",    0xDC2626, "NESN",
        {0xDC2626, 0xBD1E2D, 0xFFFFFF, 0xE2E8F0, "RED SOX WIN"}},
    {110, "BAL", "BALTIMORE ORIOLES",     "ORIOLES",   103, 201, "ALE", "AL EAST",    0xFB5607, "MASN",
        {0xFB5607, 0xDF4601, 0x000000, 0x18181B, "ORIOLES WIN"}},
    {139, "TBR", "TAMPA BAY RAYS",        "RAYS",      103, 201, "ALE", "AL EAST",    0x8FBCE6, "FDSSUN",
        {0x8FBCE6, 0x8FBCE6, 0x000000, 0x18181B, "RAYS WIN"}},
    {141, "TOR", "TORONTO BLUE JAYS",     "BLUE JAYS", 103, 201, "ALE", "AL EAST",    0x2563EB, "SN",
        {0x2563EB, 0x134A8E, 0xFFFFFF, 0xCBD5E1, "BLUE JAYS WIN"}},

    // AL Central (202)
    {114, "CLE", "CLEVELAND GUARDIANS",   "GUARDIANS", 103, 202, "ALC", "AL CENTRAL", 0xE31937, "CLEG",
        {0xE31937, 0xC8102E, 0xFFFFFF, 0xE2E8F0, "GUARDIANS WIN"}},
    {116, "DET", "DETROIT TIGERS",        "TIGERS",    103, 202, "ALC", "AL CENTRAL", 0xFA4616, "FDSDET",
        {0xFA4616, 0xFA4616, 0x000000, 0x18181B, "TIGERS WIN"}},
    {118, "KCR", "KANSAS CITY ROYALS",    "ROYALS",    103, 202, "ALC", "AL CENTRAL", 0x3B82F6, "FDSKC",
        {0x3B82F6, 0x004687, 0xFFFFFF, 0xCBD5E1, "ROYALS WIN"}},
    {142, "MIN", "MINNESOTA TWINS",       "TWINS",     103, 202, "ALC", "AL CENTRAL", 0xD31145, "TWINS",
        {0xD31145, 0xD31145, 0xFFFFFF, 0xE2E8F0, "TWINS WIN"}},
    {145, "CWS", "CHICAGO WHITE SOX",     "WHITE SOX", 103, 202, "ALC", "AL CENTRAL", 0xD4D4D8, "CHSN",
        {0xD4D4D8, 0xE4E4E7, 0x000000, 0x52525B, "WHITE SOX WIN"}},

    // AL West (200)
    {117, "HOU", "HOUSTON ASTROS",        "ASTROS",    103, 200, "ALW", "AL WEST",    0xEB6E1F, "SCHN",
        {0xEB6E1F, 0xEB6E1F, 0x000000, 0x18181B, "ASTROS WIN"}},
    {136, "SEA", "SEATTLE MARINERS",      "MARINERS",  103, 200, "ALW", "AL WEST",    0x00A99D, "ROOT",
        {0x00A99D, 0x005C5C, 0xFFFFFF, 0xCBD5E1, "MARINERS WIN"}},
    {140, "TEX", "TEXAS RANGERS",         "RANGERS",   103, 200, "ALW", "AL WEST",    0x2563EB, "RSN",
        {0x2563EB, 0x003278, 0xFFFFFF, 0xCBD5E1, "RANGERS WIN"}},
    {108, "LAA", "LOS ANGELES ANGELS",    "ANGELS",    103, 200, "ALW", "AL WEST",    0xEF4444, "FDSW",
        {0xEF4444, 0xBA0021, 0xFFFFFF, 0xE2E8F0, "ANGELS WIN"}},
    {133, "ATH", "ATHLETICS",             "ATHLETICS", 103, 200, "ALW", "AL WEST",    0x16A34A, "NBCSCA",
        {0x16A34A, 0x003831, 0xFFFFFF, 0xCBD5E1, "ATHLETICS WIN"}},

    // NL East (204)
    {144, "ATL", "ATLANTA BRAVES",        "BRAVES",    104, 204, "NLE", "NL EAST",    0xE11D48, "FDSSO",
        {0xE11D48, 0xCE1141, 0xFFFFFF, 0xE2E8F0, "BRAVES WIN"}},
    {143, "PHI", "PHILADELPHIA PHILLIES", "PHILLIES",  104, 204, "NLE", "NL EAST",    0xE81828, "NBCSP",
        {0xE81828, 0xE81828, 0xFFFFFF, 0xE2E8F0, "PHILLIES WIN"}},
    {121, "NYM", "NEW YORK METS",         "METS",      104, 204, "NLE", "NL EAST",    0xFF5910, "SNY",
        {0xFF5910, 0xFF5910, 0x000000, 0x18181B, "METS WIN"}},
    {146, "MIA", "MIAMI MARLINS",         "MARLINS",   104, 204, "NLE", "NL EAST",    0x00A3E0, "FDSFL",
        {0x00A3E0, 0x00A3E0, 0x000000, 0x18181B, "MARLINS WIN"}},
    {120, "WSH", "WASHINGTON NATIONALS",  "NATIONALS", 104, 204, "NLE", "NL EAST",    0xDC2626, "MASN",
        {0xDC2626, 0xAB0003, 0xFFFFFF, 0xE2E8F0, "NATIONALS WIN"}},

    // NL Central (205)
    {158, "MIL", "MILWAUKEE BREWERS",     "BREWERS",   104, 205, "NLC", "NL CENTRAL", 0xFFC52F, "FDSWI",
        {0xFFC52F, 0xFFC52F, 0x000000, 0x18181B, "BREWERS WIN"}},
    {112, "CHC", "CHICAGO CUBS",          "CUBS",      104, 205, "NLC", "NL CENTRAL", 0x2563EB, "MARQ",
        {0x2563EB, 0x0E3386, 0xFFFFFF, 0xCBD5E1, "CUBS WIN"}},
    {138, "STL", "ST. LOUIS CARDINALS",   "CARDINALS", 104, 205, "NLC", "NL CENTRAL", 0xC41E3A, "FDSMW",
        {0xC41E3A, 0xC41E3A, 0xFFFFFF, 0xE2E8F0, "CARDINALS WIN"}},
    {113, "CIN", "CINCINNATI REDS",       "REDS",      104, 205, "NLC", "NL CENTRAL", 0xEF4444, "FDSOH",
        {0xEF4444, 0xC6011F, 0xFFFFFF, 0xE2E8F0, "REDS WIN"}},
    {134, "PIT", "PITTSBURGH PIRATES",    "PIRATES",   104, 205, "NLC", "NL CENTRAL", 0xFDB827, "SNP",
        {0xFDB827, 0xFDB827, 0x000000, 0x18181B, "PIRATES WIN"}},

    // NL West (203)
    {137, "SFG", "SAN FRANCISCO GIANTS",  "GIANTS",    104, 203, "NLW", "NL WEST",    0xFD5A1E, "NBCSBA",
        {0xFD5A1E, 0xFD5A1E, 0x000000, 0x18181B, "GIANTS WIN"}},
    {119, "LAD", "LOS ANGELES DODGERS",   "DODGERS",   104, 203, "NLW", "NL WEST",    0x1D63DC, "SNLA",
        {0x1D63DC, 0x005A9C, 0xFFFFFF, 0xCBD5E1, "DODGERS WIN"}},
    {135, "SDP", "SAN DIEGO PADRES",      "PADRES",    104, 203, "NLW", "NL WEST",    0xFFC425, "SDPA",
        {0xFFC425, 0xFFC425, 0x000000, 0x18181B, "PADRES WIN"}},
    {109, "ARI", "ARIZONA DIAMONDBACKS",  "D-BACKS",   104, 203, "NLW", "NL WEST",    0xE31937, "ARID",
        {0xE31937, 0xA71930, 0xFFFFFF, 0xE2E8F0, "D-BACKS WIN"}},
    {115, "COL", "COLORADO ROCKIES",      "ROCKIES",   104, 203, "NLW", "NL WEST",    0x9370DB, "COLR",
        {0x9370DB, 0x33006F, 0xFFFFFF, 0xCBD5E1, "ROCKIES WIN"}},
};

static const MlbTeamInfo kUnknownTeam = {
    0, "MLB", "MAJOR LEAGUE BASEBALL", "MLB", 103, 201, "MLB", "MLB", 0xFFFFFF, "",
    {0xFFFFFF, 0xFFFFFF, 0x000000, 0x52525B, "BALLGAME"}
};

const MlbTeamInfo* mlb_team_by_id(uint16_t team_id) {
    for (size_t i = 0; i < sizeof(kTeams) / sizeof(kTeams[0]); ++i) {
        if (kTeams[i].id == team_id) return &kTeams[i];
    }
    return &kUnknownTeam;
}

const MlbTeamInfo* mlb_team_by_index(size_t idx) {
    if (idx >= sizeof(kTeams) / sizeof(kTeams[0])) return &kUnknownTeam;
    return &kTeams[idx];
}

size_t mlb_team_count() {
    return sizeof(kTeams) / sizeof(kTeams[0]);
}

uint32_t mlb_team_accent_by_id(uint16_t team_id) {
    return mlb_team_by_id(team_id)->theme.accent_primary;
}

const TeamTheme& mlb_team_theme_by_id(uint16_t team_id) {
    return mlb_team_by_id(team_id)->theme;
}

const char* mlb_team_tricode_by_id(uint16_t team_id, const char* fallback_abbr) {
    const MlbTeamInfo* t = mlb_team_by_id(team_id);
    if (t->id != 0) return t->tricode;
    if (fallback_abbr && fallback_abbr[0] != '\0') return fallback_abbr;
    return "MLB";
}
