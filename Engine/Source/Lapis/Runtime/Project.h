#pragma once
// A game project is a folder containing `project.lapis` plus content
// (Scenes/, Scripts/, Models/, Textures/). Packaged games ship that folder
// as `Content/` next to the game executable.
//
//   # project.lapis
//   Name=Sandbox
//   StartupScene=Scenes/Main.scene
//   MainScript=Scripts/Game.luau
//   Width=1280
//   Height=720
//   VSync=true
//   MSAA=4

#include <optional>
#include <string>

#include "Lapis/Core/Base.h"
#include "Lapis/Renderer/GraphicsSettings.h"

namespace Lapis {

// Export (packaging) options, edited in the editor's Export Game dialog and
// stored as "Export.*" keys in project.lapis.
struct ExportSettings {
    std::string GameName;              // exe + window title; empty = project name
    std::string Version = "1.0.0";
    std::string Company;
#if defined(_WIN32)
    std::string Platform = "Windows";  // Windows | Linux (more later); default = this PC
#else
    std::string Platform = "Linux";
#endif
    std::string OutputDir;             // empty = Export/<GameName> next to the engine
    std::string IconPath;              // .ico for the game exe (Windows), relative to the project or absolute
    bool Console = false;              // the game opens a console window showing the log
    bool WriteLogs = true;             // Logs/<Game>.log next to the exe
    bool CleanOutput = true;           // delete the previous Content/ first
    bool ExcludeDevFiles = true;       // skip Saved/, Logs/, Export/, .blend, backups
    bool OpenFolder = true;            // open the output folder when done (editor)
};

struct Project {
    std::string Name = "Untitled";
    std::string StartupScene = "Scenes/Main.scene";
    std::string MainScript;            // optional global script run at startup
    u32  Width = 1280;                 // game window size
    u32  Height = 720;

    // Game graphics settings: baked into the exported game as its defaults
    // ("Graphics.*" keys). Players can override them at runtime through the
    // Luau Graphics library (saved to Saved/graphics.cfg).
    GraphicsSettings Graphics = GraphicsSettings::FromPreset(GraphicsSettings::Preset::High);

    // Graphics API of the exported game: "Auto" (DirectX 12 on Windows,
    // OpenGL elsewhere), "DirectX 12" or "OpenGL". Falls back to OpenGL
    // automatically if the chosen API can't start on a player's PC.
    std::string GraphicsAPI = "Auto";

    ExportSettings Export;

    // Multithreading (job system). 0 workers = automatic (CPU threads - 1).
    bool  Multithreading = true;
    u32   WorkerThreads = 0;

    std::string Directory;             // folder that contains project.lapis

    static constexpr const char* FileName = "project.lapis";

    static std::optional<Project> Load(const std::string& directory);
    static std::optional<Project> Parse(const std::string& text, const std::string& directory);
    std::string Serialize() const;
    bool Save() const;

    std::string Path(const std::string& relative) const;
    std::string GameName() const { return Export.GameName.empty() ? Name : Export.GameName; }
};

} // namespace Lapis
