// Runs one Lua file with the Lua of third_party/lua: lua_main FILE ROOT [ARGUMENT]. `ROOT` is the repository, the exit code is what the file returns.
extern "C"
{
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}
#include "util/clock.h"
#include "util/file_io.h"

#include <cstdio>

namespace
{
    int luaReadText(lua_State *L) // readText(path): nil when there is no such file
    {
        std::string text;
        if (!sa_util::readFile(luaL_checkstring(L, 1), text))
            return 0;
        return lua_pushlstring(L, text.data(), text.size()), 1;
    }
    int milliseconds(lua_State *L) { return lua_pushnumber(L, sa_clock::nowMsF()), 1; } // of a real clock, for what something costs
    int trace(lua_State *L) // trace(message [, thread])
    {
        lua_State *of = lua_isthread(L, 2) ? lua_tothread(L, 2) : L;
        return luaL_traceback(L, of, luaL_tolstring(L, 1, nullptr), of == L ? 1 : 0), 1;
    }
}

int main(int argc, char **argv)
{
    if (argc != 3 && argc != 4)
        return 2;
    lua_State *L = luaL_newstate();
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1); // third_party/lua holds only what the game uses: no io, os, debug
    luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_register(L, "readText", luaReadText);
    lua_register(L, "trace", trace);
    lua_pushstring(L, argv[2]);
    lua_setglobal(L, "ROOT");
    lua_register(L, "milliseconds", milliseconds);
    lua_pushstring(L, argc == 4 ? argv[3] : "");
    lua_setglobal(L, "ARGUMENT");
    if (luaL_dofile(L, argv[1]) != LUA_OK)
        return std::fprintf(stderr, "%s\n", lua_tostring(L, -1)), 1;
    return static_cast<int>(lua_tointeger(L, -1));
}
