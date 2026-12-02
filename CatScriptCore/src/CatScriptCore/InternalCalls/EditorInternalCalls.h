#pragma once

// The editor's side of the script API (CatEngine::Editor, Gizmos, Handles). Included by
// InternalCalls.h inside its extern "C" block (it defines CE_ADD_INTERNAL_CALL). These only do
// something in the editor; in a built game they are never bound and the wrappers do nothing.
//
// Strings are passed as std::string* where the engine edits them in place: the engine and
// scripts share the same C++ runtime, so the object can be modified directly.

// ---- Inspector / window widgets ----
CE_ADD_INTERNAL_CALL(Editor_Label, void, const char *);
CE_ADD_INTERNAL_CALL(Editor_Header, void, const char *);
CE_ADD_INTERNAL_CALL(Editor_Separator, void);
CE_ADD_INTERNAL_CALL(Editor_Space, void, float);
CE_ADD_INTERNAL_CALL(Editor_SameLine, void);
CE_ADD_INTERNAL_CALL(Editor_HelpBox, void, const char *, int32_t);
CE_ADD_INTERNAL_CALL(Editor_Button, bool, const char *);
CE_ADD_INTERNAL_CALL(Editor_Toggle, bool, const char *, bool *);
CE_ADD_INTERNAL_CALL(Editor_Float, bool, const char *, float *, float);
CE_ADD_INTERNAL_CALL(Editor_Slider, bool, const char *, float *, float, float);
CE_ADD_INTERNAL_CALL(Editor_Int, bool, const char *, int32_t *);
CE_ADD_INTERNAL_CALL(Editor_Vector2, bool, const char *, CatEngine::Vector2 *);
CE_ADD_INTERNAL_CALL(Editor_Vector3, bool, const char *, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Editor_Vector4, bool, const char *, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(Editor_Color, bool, const char *, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(Editor_TextField, bool, const char *, std::string *);
CE_ADD_INTERNAL_CALL(Editor_TextArea, bool, const char *, std::string *, int32_t);
CE_ADD_INTERNAL_CALL(Editor_Dropdown, bool, const char *, int32_t *, const char *const *, int32_t);
CE_ADD_INTERNAL_CALL(Editor_ObjectField, bool, const char *, uint64_t *);
CE_ADD_INTERNAL_CALL(Editor_PrefabField, bool, const char *, uint64_t *);
CE_ADD_INTERNAL_CALL(Editor_BeginFoldout, bool, const char *);
CE_ADD_INTERNAL_CALL(Editor_EndFoldout, void);
CE_ADD_INTERNAL_CALL(Editor_PushID, void, const char *);
CE_ADD_INTERNAL_CALL(Editor_PopID, void);
CE_ADD_INTERNAL_CALL(Editor_OpenWindow, void, const char *);
CE_ADD_INTERNAL_CALL(Editor_SetPackageSetting, void, const char *, const char *, const char *);

// ---- Registration (CE_FIELD, CE_MENU_ITEM, CE_TOOLBAR_BUTTON, CE_EDITOR_WINDOW, CE_CONTEXT_MENU) ----
CE_ADD_INTERNAL_CALL(Editor_FieldSetting, void, int32_t, float, float, const char *);
CE_ADD_INTERNAL_CALL(Editor_RegisterMenuItem, void, const char *, const char *, void (*)());
CE_ADD_INTERNAL_CALL(Editor_RegisterToolbarButton, void, const char *, const char *, void (*)());
CE_ADD_INTERNAL_CALL(Editor_RegisterWindow, void, const char *, void (*)());
CE_ADD_INTERNAL_CALL(Editor_IsQuerying, bool);
CE_ADD_INTERNAL_CALL(Editor_ContextMenuLabel, void, const char *);

// ---- Selection / undo ----
CE_ADD_INTERNAL_CALL(Editor_GetSelectionCount, int32_t);
CE_ADD_INTERNAL_CALL(Editor_GetSelected, uint64_t, int32_t);
CE_ADD_INTERNAL_CALL(Editor_SetSelection, void, const uint64_t *, int32_t);
CE_ADD_INTERNAL_CALL(Editor_RecordUndo, void, const char *);
CE_ADD_INTERNAL_CALL(Editor_PerformUndo, void, bool);
CE_ADD_INTERNAL_CALL(Editor_IsPlaying, bool);

// ---- Gizmos (OnDrawGizmos / OnDrawGizmosSelected) ----
CE_ADD_INTERNAL_CALL(Gizmos_SetColor, void, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(Gizmos_DrawLine, void, CatEngine::Vector3 *, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Gizmos_DrawWireBox, void, CatEngine::Vector3 *, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Gizmos_DrawWireCircle, void, CatEngine::Vector3 *, float);
CE_ADD_INTERNAL_CALL(Gizmos_DrawLabel, void, CatEngine::Vector3 *, const char *);

// ---- Scene view ----
CE_ADD_INTERNAL_CALL(Editor_SceneViewMouseOver, bool);
CE_ADD_INTERNAL_CALL(Editor_SceneViewMouseWorld, bool, CatEngine::Vector3 *);

// ---- Handles (OnSceneGUI) ----
CE_ADD_INTERNAL_CALL(Handles_PositionHandle, bool, const char *, CatEngine::Vector3 *);
