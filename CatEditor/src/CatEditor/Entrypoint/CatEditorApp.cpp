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
        if (args.Count > 1 && !RenderAPI::HasCommandLineOverride())
            if (auto renderer = ProjectSerializer::ReadRenderer(args[1]))
                RenderAPI::SetPreferred(*renderer);

        Application* app = new Application(spec);
        app->PushLayer(new EditorLayer);

        return app;
    }
}
