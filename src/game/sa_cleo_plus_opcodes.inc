// [sa] Commands of CLEO+ and of other CLEO plug-ins that this build runs itself (src/game/sa_cleo_plus.cpp). Same format as
// sa_cleo_opcodes.inc (read by sa_cleo.cpp and by tools/cleo_opcodes.py, which parses the CLEO_OP lines).
// Names and operand lists follow the public command lists (Sanny Builder Library, CLEO+ readme): see docs/CLEO.md "CLEO+".
// A command that needs the PC game's memory layout or calls PC code is NOT here: it stays unknown and stops the script.
//   operands: i int  f float  n int or float  s text  l jump label  c ped  v vehicle  j object   (outputs) I F N S

// ---- switch tables (the game's own: 0871 / 0872) ----
CLEO_OP(0x0871, "SWITCH_START", "iiilnlnlnlnlnlnlnl", Host)    // value, case count, has default, default label, 7 x (case, label)
CLEO_OP(0x0872, "SWITCH_CONTINUED", "nlnlnlnlnlnlnlnlnl", Host) // 9 more (case, label) pairs

// ---- ini files inside the mod folder ----
CLEO_OP(0x0AF0, "READ_INT_FROM_INI_FILE", "sssI", Host)
CLEO_OP(0x0AF1, "WRITE_INT_TO_INI_FILE", "isss", Host)
CLEO_OP(0x0AF2, "READ_FLOAT_FROM_INI_FILE", "sssF", Host)
CLEO_OP(0x0AF3, "WRITE_FLOAT_TO_INI_FILE", "fsss", Host)
CLEO_OP(0x0AF4, "READ_STRING_FROM_INI_FILE", "sssS", Host)
CLEO_OP(0x0AF5, "WRITE_STRING_TO_INI_FILE", "ssss", Host)

// ---- the PC game's input and state tests ----
CLEO_OP(0x0A4A, "GET_PC_MOUSE_MOVEMENT", "FF", Host)          // no mouse look here: 0, 0
CLEO_OP(0x0A4B, "IS_PC_USING_JOYPAD", "", Host)               // the gamepad or the touch pad was used last, not the keyboard / mouse
CLEO_OP(0x0E25, "IS_ON_CUTSCENE", "", Host)                   // false: the cutscene state is not read in this version
CLEO_OP(0x0EB7, "IS_ON_SCRIPTED_CUTSCENE", "", Host)          // false, same reason
CLEO_OP(0x0E1D, "IS_ON_MISSION", "", Host)                    // the main script's ONMISSION variable
CLEO_OP(0x0E40, "GET_CURRENT_HOUR", "I", Host)                // CClock::ms_nGameClockHours
CLEO_OP(0x0E4D, "RANDOM_PERCENT", "i", Host)
CLEO_OP(0x0EBC, "GENERATE_RANDOM_INT_IN_RANGE_WITH_SEED", "iiiI", Host)
CLEO_OP(0x0E3D, "IS_KEY_JUST_PRESSED", "i", Host)             // Windows virtual-key code, same mapping as 0AB0

CLEO_OP(0x0EFE, "GET_LOADED_LIBRARY", "sI", Host)              // 0 and false: no PC plug-in is ever loaded here

// ---- distance tests (sphere of the radius, positions of the entities) ----
CLEO_OP(0x0EBE, "LOCATE_CAMERA_DISTANCE_TO_COORDINATES", "ffff", Host)
CLEO_OP(0x0EEA, "LOCATE_CHAR_DISTANCE_TO_COORDINATES", "cffff", Host)
CLEO_OP(0x0EEB, "LOCATE_CAR_DISTANCE_TO_COORDINATES", "vffff", Host)
CLEO_OP(0x0EE4, "LOCATE_CHAR_DISTANCE_TO_CHAR", "ccf", Host)
CLEO_OP(0x0EE5, "LOCATE_CHAR_DISTANCE_TO_CAR", "cvf", Host)
CLEO_OP(0x0EE6, "LOCATE_CHAR_DISTANCE_TO_OBJECT", "cjf", Host)
CLEO_OP(0x0EE7, "LOCATE_CAR_DISTANCE_TO_OBJECT", "vjf", Host)
CLEO_OP(0x0EE8, "LOCATE_CAR_DISTANCE_TO_CAR", "vvf", Host)
CLEO_OP(0x0EE9, "LOCATE_OBJECT_DISTANCE_TO_OBJECT", "jjf", Host)

// ---- lists (per script) ----
CLEO_OP(0x0E72, "CREATE_LIST", "iI", Host)
CLEO_OP(0x0E73, "DELETE_LIST", "i", Host)
CLEO_OP(0x0E74, "LIST_ADD", "in", Host)
CLEO_OP(0x0E75, "LIST_REMOVE_VALUE", "in", Host)
CLEO_OP(0x0E76, "LIST_REMOVE_INDEX", "ii", Host)
CLEO_OP(0x0E77, "GET_LIST_SIZE", "iI", Host)
CLEO_OP(0x0E78, "GET_LIST_VALUE_BY_INDEX", "iiN", Host)
CLEO_OP(0x0E79, "RESET_LIST", "i", Host)
CLEO_OP(0x0E7A, "GET_LIST_STRING_VALUE_BY_INDEX", "iiS", Host)
CLEO_OP(0x0E7B, "LIST_ADD_STRING", "is", Host)
CLEO_OP(0x0E7C, "LIST_REMOVE_STRING_VALUE", "is", Host)
CLEO_OP(0x0E7D, "LIST_REMOVE_INDEX_RANGE", "iii", Host)
