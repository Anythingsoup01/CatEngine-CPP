#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Entrypoint.h"

#include "CatEngine/Project/ProjectSerializer.h"
#include "CatEngine/Renderer/RenderAPI.h"

#include "CatEditor/EditorLayer.h"

namespace CatEngine
{
    Application* CreateApplication(const ApplicationCommandLineArgs& args)
    {
        CE_PROFILE_FUNCTION();
        ApplicationSpecification spec;
        spec.Name = "CatEditor";
        spec.CommandlineArgs = args;
        spec.IsEditor = true;

        // The project's renderer (Settings > Graphics), unless --renderer said otherwise: the
        // window, and so the graphics API, exists before the project is opened.
        if (args.Count > 1 && !RenderAPI::HasCommandLineOverride()) {
            if (std::string(args[1]) == "--new-project") {
                // A VR project (--template vr) is on Vulkan, which OpenXR renders through.
                for (int i = 4; i + 1 < (int)args.Count; ++i)
                    if (std::string(args[i]) == "--template" && (std::string(args[i + 1]) == "vr" || std::string(args[i + 1]) == "VR") &&
                        RenderAPI::IsAvailable(RenderAPI::API::Vulkan))
                        RenderAPI::SetPreferred(RenderAPI::API::Vulkan);
            } else if (auto renderer = ProjectSerializer::ReadRenderer(args[1])) {
                RenderAPI::SetPreferred(*renderer);
            }
        }

        Application* app = new Application(spec);
        app->PushLayer(new EditorLayer);

        return app;
    }
}
