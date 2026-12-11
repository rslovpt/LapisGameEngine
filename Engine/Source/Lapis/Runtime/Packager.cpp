#include "Lapis/Runtime/Packager.h"

#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>
#include <set>

#include "luacode.h"

#include "Lapis/Core/Memory.h"

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#endif

#include "Lapis/Core/FileSystem.h"
#include "Lapis/Core/Log.h"
#include "Lapis/Scene/Scene.h"
#include "Lapis/Scene/SceneSerializer.h"
#include "Lapis/Scripting/ScriptEngine.h"

namespace fs = std::filesystem;

namespace Lapis::Packager {

namespace {
    bool IsBuiltinAsset(const std::string& name) {
        static const std::set<std::string> builtins = {"Cube", "Sphere", "Plane", "Checker", "White"};
        return builtins.count(name) > 0;
    }

    bool CompileCheck(const fs::path& script, Result& r) {
        auto src = FileSystem::ReadText(script.string());
        if (!src) { r.Errors.push_back("cannot read script " + script.string()); return false; }
        size_t size = 0;
        const MallocPtr<char> bytecode(luau_compile(src->data(), src->size(), nullptr, &size));
        // Luau encodes compile errors as a 0 version byte followed by the message.
        const bool ok = bytecode && size > 0 && bytecode.get()[0] != 0;
        if (!ok) r.Errors.push_back("script " + script.filename().string() + " does not compile: " +
                                    (bytecode && size > 1 ? std::string(bytecode.get() + 1, size - 1) : "?"));
        return ok;
    }
}

namespace {
    // Chunked copy so progress can be reported for big files.
    bool CopyWithProgress(const fs::path& from, const fs::path& to, u64& copied, const std::function<void()>& tick) {
        std::ifstream in(from, std::ios::binary);
        std::ofstream out(to, std::ios::binary | std::ios::trunc);
        if (!in || !out) return false;
        std::vector<char> buffer(1 << 20);
        while (in) {
            in.read(buffer.data(), (std::streamsize)buffer.size());
            const std::streamsize n = in.gcount();
            if (n <= 0) break;
            out.write(buffer.data(), n);
            if (!out) return false;
            copied += (u64)n;
            tick();
        }
        return true;
    }
}

std::string SafeName(const std::string& name) {
    std::string out;
    for (char c : name) out += (std::isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
    return out.empty() ? "Game" : out;
}

const char* HostPlatform() {
#if defined(_WIN32)
    return "Windows";
#else
    return "Linux";
#endif
}

std::string DefaultOutputDir(const Project& project, const std::string& exportsRoot) {
    return (fs::path(exportsRoot) / SafeName(project.GameName())).string();
}

namespace {
    // Files that belong to development, not to the shipped game.
    bool IsDevFile(const fs::path& rel) {
        for (const auto& part : rel) {
            const std::string p = part.string();
            if (p == "Saved" || p == "Logs" || p == "Export" || p == "__pycache__") return true;
        }
        const std::string ext = rel.extension().string();
        return ext == ".blend" || ext == ".blend1" || ext == ".bak" || ext == ".tmp" || ext == ".psd" || ext == ".kra";
    }

#if defined(_WIN32)
    // Embeds an .ico file into the exe as RT_ICON + RT_GROUP_ICON (id 1).
    bool EmbedIcon(const fs::path& exe, const fs::path& ico, std::string& error) {
        std::ifstream in(ico, std::ios::binary);
        std::vector<u8> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto u16 = [&](size_t o) { return (u32)data[o] | ((u32)data[o + 1] << 8); };
        auto u32v = [&](size_t o) { return (u32)data[o] | ((u32)data[o + 1] << 8) | ((u32)data[o + 2] << 16) | ((u32)data[o + 3] << 24); };
        if (data.size() < 6 || u16(0) != 0 || u16(2) != 1) { error = "not a valid .ico file"; return false; }
        const u32 count = u16(4);
        if (count == 0 || data.size() < 6 + count * 16) { error = "the .ico file has no images"; return false; }
        HANDLE h = BeginUpdateResourceW(exe.wstring().c_str(), FALSE);
        if (!h) { error = "cannot open the exe for writing"; return false; }
        std::vector<u8> group = {0, 0, 1, 0, u8(count & 0xFF), u8(count >> 8)};
        for (u32 i = 0; i < count; ++i) {
            const size_t e = 6 + i * 16;
            const u32 size = u32v(e + 8), offset = u32v(e + 12);
            if ((size_t)offset + size > data.size()) { EndUpdateResourceW(h, TRUE); error = "the .ico file is truncated"; return false; }
            if (!UpdateResourceW(h, MAKEINTRESOURCEW(3) /*RT_ICON*/, MAKEINTRESOURCEW(i + 1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                                 &data[offset], size)) { EndUpdateResourceW(h, TRUE); error = "UpdateResource failed"; return false; }
            for (int b = 0; b < 12; ++b) group.push_back(data[e + b]);   // width..bytesInRes
            group.push_back(u8((i + 1) & 0xFF));
            group.push_back(u8((i + 1) >> 8));
        }
        if (!UpdateResourceW(h, MAKEINTRESOURCEW(14) /*RT_GROUP_ICON*/, MAKEINTRESOURCEW(1), MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                             group.data(), (DWORD)group.size())) { EndUpdateResourceW(h, TRUE); error = "UpdateResource failed"; return false; }
        if (!EndUpdateResourceW(h, FALSE)) { error = "could not save the icon into the exe"; return false; }
        return true;
    }
#endif
}

std::string DefaultRuntimePath() {
#if defined(_WIN32)
    return (fs::path(FileSystem::ExecutableDirectory()) / "LapisPlayer.exe").string();
#else
    return (fs::path(FileSystem::ExecutableDirectory()) / "LapisPlayer").string();
#endif
}

Result Validate(const Project& project) {
    Result r;
    std::error_code ec;
    if (!fs::is_directory(project.Directory, ec)) { r.Errors.push_back("project folder not found: " + project.Directory); return r; }

    std::set<std::string> scripts;
    if (!project.MainScript.empty()) {
        scripts.insert(project.MainScript);
        if (!fs::exists(project.Path(project.MainScript))) r.Errors.push_back("main script '" + project.MainScript + "' not found");
    }
    for (auto& entry : fs::recursive_directory_iterator(project.Directory, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".luau")
            scripts.insert(fs::relative(entry.path(), project.Directory).generic_string());
    }

    for (auto& entry : fs::recursive_directory_iterator(project.Directory, ec)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".scene") continue;
        const std::string rel = fs::relative(entry.path(), project.Directory).generic_string();
        Scene scene;
        std::string err;
        auto text = FileSystem::ReadText(entry.path().string());
        if (!text || !SceneSerializer::Deserialize(scene, *text, &err, false)) { r.Errors.push_back(std::string(rel).append(": ").append(err)); continue; }
        r.Messages.push_back("scene " + rel + ": " + std::to_string(scene.EntityCount()) + " entities");
        scene.GetRegistry().Each<MeshRendererComponent>([&](EntityID, MeshRendererComponent& mr) {
            if (!IsBuiltinAsset(mr.MeshName) && !fs::exists(fs::path(project.Directory) / mr.MeshName))
                r.Errors.push_back(rel + ": missing model '" + mr.MeshName + "'");
        });
        scene.GetRegistry().Each<LuauScriptComponent>([&](EntityID, LuauScriptComponent& sc) {
            if (!fs::exists(fs::path(project.Directory) / sc.ScriptPath)) r.Errors.push_back(rel + ": missing script '" + sc.ScriptPath + "'");
        });
    }
    if (!fs::exists(project.Path(project.StartupScene))) r.Errors.push_back("startup scene '" + project.StartupScene + "' not found");

    for (const std::string& s : scripts) {
        const fs::path p = fs::path(project.Directory) / s;
        if (fs::exists(p) && CompileCheck(p, r)) r.Messages.push_back("script " + s + ": OK");
    }
    r.Ok = r.Errors.empty();
    return r;
}

Result Package(const Project& project, const std::string& runtimePath, const std::string& outputDir, const ProgressFn& progress) {
    auto report = [&](float f, const std::string& step) { if (progress) progress(f, step); };
    report(0.0f, "Validating project...");
    Result r = Validate(project);
    if (!r.Ok) return r;
    r.Ok = false;

    std::error_code ec;
    const ExportSettings& opt = project.Export;
    if (!opt.Platform.empty() && opt.Platform != HostPlatform()) {
        r.Errors.push_back("exporting for " + opt.Platform + " is not possible from this " + HostPlatform() + " build yet");
        return r;
    }
    if (!fs::exists(runtimePath, ec)) { r.Errors.push_back("runtime not found: " + runtimePath); return r; }
    fs::path icon;
    if (!opt.IconPath.empty()) {
        icon = fs::path(opt.IconPath).is_absolute() ? fs::path(opt.IconPath) : fs::path(project.Directory) / opt.IconPath;
        if (!fs::exists(icon, ec)) { r.Errors.push_back("icon not found: " + icon.string()); return r; }
        if (icon.extension() != ".ico") { r.Errors.push_back("the icon must be a .ico file: " + icon.string()); return r; }
    }

    // Plan the copy so progress can be measured in bytes.
    struct Item { fs::path From, To; u64 Size; };
    std::vector<Item> items;
    std::vector<fs::path> dirs;
    const std::string name = SafeName(project.GameName());
    const fs::path out(outputDir);
    const fs::path exe = out / (name + fs::path(runtimePath).extension().string());
    items.push_back({runtimePath, exe, (u64)fs::file_size(runtimePath, ec)});
    for (auto& entry : fs::recursive_directory_iterator(project.Directory)) {
        const fs::path rel = fs::relative(entry.path(), project.Directory);
        if (rel.empty() || rel.string()[0] == '.') continue;
        if (opt.ExcludeDevFiles && IsDevFile(rel)) continue;
        if (rel == fs::path(Project::FileName)) continue;   // written below with the export name
        if (entry.is_directory()) dirs.push_back(out / "Content" / rel);
        else items.push_back({entry.path(), out / "Content" / rel, (u64)entry.file_size(ec)});
    }
    u64 total = 0;
    for (const Item& it : items) total += it.Size;
    total = std::max<u64>(total, 1);

    report(0.1f, "Preparing output folder...");
    if (opt.CleanOutput) fs::remove_all(out / "Content", ec);
    ec.clear();
    fs::create_directories(out / "Content", ec);
    if (ec) { r.Errors.push_back("cannot create " + out.string() + ": " + ec.message()); return r; }
    for (const fs::path& d : dirs) fs::create_directories(d, ec);

    u64 copied = 0;
    for (const Item& it : items) {
        const std::string label = it.To == exe ? exe.filename().string() : fs::relative(it.To, out).generic_string();
        auto tick = [&] { report(0.1f + 0.9f * (float)copied / (float)total, "Copying " + label); };
        tick();
        if (!CopyWithProgress(it.From, it.To, copied, tick)) { r.Errors.push_back("copy failed: " + label); return r; }
        if (it.To != exe) ++r.FilesCopied;
    }
    fs::permissions(exe, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);

    // The shipped project file carries the game's name.
    Project shipped = project;
    shipped.Name = project.GameName();
    shipped.Export.OutputDir.clear();
    if (!FileSystem::WriteText((out / "Content" / Project::FileName).string(), shipped.Serialize())) {
        r.Errors.push_back("could not write Content/project.lapis");
        return r;
    }
    ++r.FilesCopied;

    if (!icon.empty()) {
#if defined(_WIN32)
        std::string iconError;
        if (EmbedIcon(exe, icon, iconError)) r.Messages.push_back("icon: " + icon.filename().string());
        else r.Messages.push_back("warning: icon not applied (" + iconError + ")");
#else
        r.Messages.push_back("warning: icons are embedded on Windows only");
#endif
    }

    std::string readme = project.GameName() + (opt.Version.empty() ? "" : " " + opt.Version) + "\n";
    if (!opt.Company.empty()) readme += "by " + opt.Company + "\n";
    readme += "\nMade with the Lapis Engine.\nRun " + exe.filename().string() + " to play.";
    if (opt.WriteLogs) readme += " Logs are written to the Logs folder next to it.";
    readme += "\n";
    FileSystem::WriteText((out / "README.txt").string(), readme);

    r.OutputDir = out.string();
    r.ExePath = exe.string();
    r.Ok = true;
    report(1.0f, "Done");
    LAPIS_INFO("Packaged '{}' -> {} ({} files)", project.Name, r.OutputDir, r.FilesCopied);
    return r;
}

} // namespace Lapis::Packager
