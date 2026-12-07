#pragma once
// Embedded Luau scripting.
//
// A script file returns a table of callbacks; each entity with a
// LuauScriptComponent gets its own instance (a table whose __index is the
// script table), so per-entity state lives on `self`:
//
//   -- Content/Scripts/Spinner.luau
//   local Spinner = {}
//   Spinner.Speed = 90
//   function Spinner:OnStart() print("hello from", self.Entity.Name) end
//   function Spinner:OnUpdate(dt)
//       local r = self.Entity.Rotation
//       self.Entity.Rotation = r + Vector3.new(0, self.Speed * dt, 0)
//   end
//   function Spinner:OnCollision(other) end
//   return Spinner
//
// See Docs/Scripting.md for the full API.

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "Lapis/Core/Base.h"
#include "Lapis/Renderer/GraphicsSettings.h"
#include "Lapis/Scene/Registry.h"

struct lua_State;

namespace Lapis {
// Key name -> Key value as used by Input.* in scripts ("W", "Space", "F1"...); -1 if unknown.
int ScriptKeyFromName(const std::string& name);
}

namespace Lapis {

class Scene;

struct LuauScriptComponent {
    std::string ScriptPath;      // relative to the scene's asset root
    int  InstanceRef = -1;       // registry ref of the per-entity instance table
    bool Started = false;
    bool Failed = false;
};

class ScriptEngine : NonCopyable {
public:
    explicit ScriptEngine(Scene* scene);
    ~ScriptEngine();

    // Runs a chunk of code in its own sandboxed environment. Returns false
    // on compile/runtime errors (which are logged and recorded).
    bool RunString(const std::string& source, const std::string& chunkName = "=string");
    bool RunFile(const std::string& path);

    // Lifecycle hooks driven by the Scene.
    void StartEntity(EntityID id);
    void UpdateEntities(float dt);
    void DispatchCollision(EntityID self, EntityID other);
    void DestroyEntity(EntityID id);

    // Hot reload: re-compiles scripts whose files changed on disk (e.g. saved
    // from VS Code) and swaps the new functions into running instances.
    // Called automatically twice a second from UpdateEntities.
    int  ReloadChangedScripts();
    bool HotReloadEnabled = true;

    lua_State* GetState() const { return m_State.get(); }
    Scene*     GetScene() const { return m_Scene; }

    const std::vector<std::string>& GetErrors() const { return m_Errors; }
    void ReportError(const std::string& message);

    // Set by App.Quit() from scripts; polled by the runtime.
    bool QuitRequested = false;
    std::string RequestedTitle;
    int  CursorLockRequest = -1;   // -1 = no request, 0 = unlock, 1 = lock

    // Luau Graphics library state. The runtime copies its current settings in
    // every frame (unless a script has unapplied edits) and applies them when
    // a script calls Graphics.Apply().
    GraphicsSettings Graphics;
    GraphicsSettings GraphicsDefaults;   // the game's baked-in settings (Graphics.Reset)
    GPUInfo GPU;
    bool GraphicsEdited = false;         // Set() called since the last sync/apply
    bool GraphicsApplyRequested = false;

private:
    int  LoadModule(const std::string& path);           // returns registry ref or -1 (cached)
    int  CompileModule(const std::string& path);        // fresh compile, not cached
    long long FileStamp(const std::string& path) const;
    bool CallMethod(int instanceRef, const char* method, int nargs, EntityID entityForErrors);

    struct StateDeleter { void operator()(lua_State* L) const noexcept; };
    std::unique_ptr<lua_State, StateDeleter> m_State;   // owns the VM (lua_close on destruction)
    lua_State* State() const { return m_State.get(); }
    Scene*     m_Scene = nullptr;
    std::unordered_map<std::string, int> m_Modules;      // path -> registry ref of script table
    std::unordered_map<std::string, long long> m_Stamps; // path -> file timestamp when loaded
    float m_ReloadTimer = 0.0f;
    std::vector<std::string> m_Errors;
};

} // namespace Lapis
