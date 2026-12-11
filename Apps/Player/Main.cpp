// LapisPlayer - the game runtime. Loads a project folder (project.lapis +
// content) and runs it. Packaged games are a renamed copy of this exe with
// the project in Content/ next to it.
//
// Usage: LapisPlayer [--project <dir>] [--console] [--headless]
//                    [--frames N] [--screenshot file.bmp] [--fail-on-script-error]
//                    [--width W --height H]
//
// Dev keys: F1 = toggle collider debug view, F12 = screenshot into Logs/.

#include <filesystem>

#include "../Common/AppUtils.h"

#include "Lapis/Lapis.h"
#include "Lapis/Runtime/Packager.h"
#include "Lapis/Runtime/EntryPoint.h"

using namespace Lapis;

class PlayerApp : public Application {
public:
    PlayerApp(const ApplicationSpec& spec, Project project, bool failOnScriptError)
        : Application(spec), m_Project(std::move(project)), m_FailOnScriptError(failOnScriptError) {}

protected:
    bool OnInit() override {
        auto scene = CreateRef<Scene>(m_Project.Name);
        scene->SetAssetRoot(m_Project.Directory);
        // Packaged game (Content/ next to the exe): save next to the exe.
        if (std::filesystem::path(m_Project.Directory).filename() == "Content")
            scene->SaveDirectory = (std::filesystem::path(LapisApp::ExeDir()) / "Saved").string();
        if (!m_Project.StartupScene.empty()) {
            if (!SceneSerializer::Load(*scene, m_Project.Path(m_Project.StartupScene)))
                LAPIS_ERROR("Startup scene '{}' failed to load - starting with an empty scene", m_Project.StartupScene);
        }
        SetScene(scene);
        ApplyProjectSettings(m_Project);
        // A player's own choices (saved by the game's Graphics.Save()) win over the defaults.
        GraphicsSettings mine = m_Project.Graphics;
        const std::string saved = (std::filesystem::path(scene->SaveDirectory) / "graphics.cfg").string();
        if (mine.LoadFile(saved)) {
            LAPIS_INFO("Loaded player graphics settings from {}", saved);
            ApplyGraphicsSettings(mine);
        }
        if (!m_Project.MainScript.empty()) scene->GetScripts().RunFile(m_Project.MainScript);
        return true;
    }

    void OnUpdate(float) override {
        if (Input::WasKeyPressed(Key::F1)) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
        if (Input::WasKeyPressed(Key::F12)) {
            const std::string dir = (std::filesystem::path(LapisApp::ExeDir()) / "Logs").string();
            std::filesystem::create_directories(dir);
            SaveScreenshot(dir + "/screenshot_" + std::to_string(GetTime().FrameIndex) + ".bmp");
        }
    }

    void OnShutdown() override {
        if (!m_FailOnScriptError || !GetScene()) return;
        const size_t errors = GetScene()->GetScripts().GetErrors().size();
        if (errors > 0) {
            LAPIS_ERROR("{} script error(s) occurred - exiting with failure (--fail-on-script-error)", errors);
            Quit(3);
        }
    }

private:
    Project m_Project;
    bool m_FailOnScriptError;
};

Application* Lapis::CreateApplication(int argc, char** argv) {
    LapisApp::Args args(argc, argv);
    if (args.Has("--console")) LapisApp::AttachConsole();
    if (args.Has("--headless")) LapisApp::SetEnv("LAPIS_HEADLESS", "1");

    const std::string projectDir = LapisApp::FindProject(args.Value("--project"));
    if (projectDir.empty()) {
        LapisApp::ShowError("Lapis Player", "No project found.\nRun with --project <folder containing project.lapis>, "
                                            "or place the project in a 'Content' folder next to the executable.");
        return nullptr;
    }
    auto project = Project::Load(projectDir);
    if (!project) {
        LapisApp::ShowError("Lapis Player", "Could not read " + projectDir + "/project.lapis");
        return nullptr;
    }

    // Export settings baked into the game.
    if (project->Export.Console && !args.Has("--console")) LapisApp::AttachConsole();

    ApplicationSpec spec;
    spec.Window.Title = project->Name;
    spec.Window.Width = std::max(1u, ParseNumberOr<u32>(args.Value("--width"), project->Width));
    spec.Window.Height = std::max(1u, ParseNumberOr<u32>(args.Value("--height"), project->Height));
    spec.Window.VSync = project->Graphics.VSync && !args.Has("--novsync");
    spec.MSAASamples = project->Graphics.MSAASamples();
    spec.WorkerThreads = project->WorkerThreads;
    if (project->Export.WriteLogs || args.Has("--console"))
        spec.LogFile = (std::filesystem::path(LapisApp::ExeDir()) / "Logs" / (Packager::SafeName(project->Name) + ".log")).string();
    spec.MaxFrames = ParseNumberOr<u64>(args.Value("--frames"), 0);
    spec.FixedFrameTime = args.Has("--fixed-dt");
    spec.GraphicsAPI = RHI::ResolveAPIChoice(args.Value("--api", project->GraphicsAPI));
    spec.ScreenshotOnExit = args.Value("--screenshot");
    return new PlayerApp(spec, *project, args.Has("--fail-on-script-error"));
}
