-- The ready-made tracks: a few places to drive through. map.route finds the streets between them, so a point only has to be near the
-- right street. To add one, drive there and read your position (F3, or the saved-spot mod). closed: it goes round, in laps. car: what
-- somebody on foot gets there.
-- Every player sends the number of a track, so add new ones at the end.
local LS, SF, LV = "Los Santos", "San Fierro and country", "Las Venturas and desert"
return {
  places = { LS, SF, LV }, -- the order in the menu
  { name = "Grove Street to the beach", place = LS, long = "2.9 km",
    { 2430, -1659 }, { 2230, -1735 }, { 1960, -1750 }, { 1530, -1735 }, { 1360, -1280 }, { 1000, -1140 }, { 640, -1400 }, { 325, -1600 } },
  { name = "Over the hills", place = SF, long = "3 km",
    { -2006, 160 }, { -2150, 320 }, { -2260, 570 }, { -2010, 800 }, { -2150, 920 }, { -2610, 1000 }, { -2400, 1180 }, { -1990, 1180 }, { -1760, 1275 } },
  { name = "Up the Strip", place = LV, long = "1.7 km",
    { 2068, 930 }, { 2068, 1500 }, { 2143, 2050 }, { 2143, 2200 }, { 2010, 2456 } },
  { name = "Down Mount Chiliad, by bike", place = SF, long = "2.6 km", car = "Sanchez",
    { -2294, -1683 }, { -2440, -2095 }, { -2250, -2250 } },
  { name = "Fort Carson to El Quebrados", place = LV, long = "3.3 km",
    { -180, 1200 }, { -420, 1500 }, { -450, 1900 }, { -880, 1900 }, { -1180, 1800 }, { -1400, 2350 }, { -1390, 2600 } },
  { name = "Redsands laps", place = LV, long = "1.2 km a lap", closed = true,
    { 1390, 2060 }, { 1520, 2180 }, { 1705, 2060 }, { 1700, 1880 }, { 1520, 1875 }, { 1390, 1940 }, { 1390, 2060 } },
  { name = "Vinewood hills", place = LS, long = "1.6 km",
    { 1500, -700 }, { 280, -1060 }, { 140, -1250 } },
  { name = "Market laps", place = LS, long = "1.1 km a lap", closed = true,
    { 1050, -1497 }, { 1050, -1140 }, { 1180, -1140 }, { 1180, -1497 }, { 1050, -1497 } },
  { name = "Downtown laps", place = SF, long = "1.5 km a lap", closed = true,
    { -1800, 600 }, { -1800, 1100 }, { -2000, 1100 }, { -2000, 600 }, { -1800, 600 } },
  { name = "Angel Pine to Flint County", place = SF, long = "3.4 km",
    { -2150, -2400 }, { -441, -2190 } },
}
