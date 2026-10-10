#pragma once
#include <vector>
namespace PhoneApps {
struct PanelSpec {
    const char *asset;
    const char *name;
    int id;
    bool active;
};
static const PanelSpec panels[] = {
    {"portmaster/phone/weaponcraftpanel", "WeaponCraftPanel", 14060002, true},
    {"portmaster/phone/todopanel", "TodoPanel", 14060012, false},
    {"portmaster/phone/snscooksta", "SNSCooksta", 14060004, true},
    {"portmaster/phone/farmreportpanel", "FarmReportPanel", 14060017, false},
    {"portmaster/phone/contactspanel", "ContactsPanel", 14060001, true},
    {"portmaster/phone/idiverpanel", "iDiverPanel", 14060003, true},
    {"portmaster/phone/ecowatcherpanel", "EcoWatcherPanel", 14060018, false},
    {"portmaster/phone/calendarpanel", "CalendarPanel", 14060008, true},
    {"portmaster/phone/app_managementpanel", "App_ManagementPanel", 14060011, true},
    {"portmaster/phone/fishcollection", "FishCollection", 14060013, false},
    {"portmaster/phone/musicpanel", "MusicPanel", 14060014, true},
    {"portmaster/phone/mailpanel", "MailPanel", 14060006, true},
    {"portmaster/phone/fishmonpanel", "FishMonPanel", 14060019, true},
    {"portmaster/phone/weatherpanel", "WeatherPanel", 14060010, true},
    {"portmaster/phone/calculatorpanel", "CalculatorPanel", 14060015, true},
    {"portmaster/phone/albumpanel", "AlbumPanel", 14060005, true},
    {"portmaster/phone/arcadepanel", "ArcadePanel", 14060016, true},
    {"portmaster/phone/app_guidepanel", "App_GuidePanel", 14060020, true},
    {"portmaster/phone/settingcollectionpanel", "SettingCollectionPanel", 14060022, true},
    {"portmaster/phone/ingameachievementapp", "InGameAchievementApp", 14060042, true},
    {"portmaster/phone/settingpanel", "SettingPanel", 14060007, false},
};
struct BindingSpec {
    const char *source;
    int source_component;
    const char *target;
    int target_component;
    std::vector<const char *> fields;
};
static const BindingSpec bindings[] = {
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/SettingPanel",
     1,
     "DavePhone/Root/Overlay/OverlayCanvas/UI_SaveLoad_Popup",
     5,
     {"saveLoadPopup"}},
    {"DavePhone/Root/Bone_Phone/ScreenCanvas/CollectionView",
     1,
     "DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/SettingCollectionPanel",
     2,
     {"panel"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/SettingCollectionPanel/SettingCollectionScroll",
     2,
     "DavePhone/Root/Bone_Phone/ScreenCanvas/CollectionView",
     1,
     {"collectionView"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/WeaponCraftPanel/NoteBook_Root/3D_Notebook/"
     "3D_Notebook01/Canvas/WeaponTreePanel/WeaponTreeLaptopPanel/ScreenArea/TreeArea",
     1,
     "DavePhone/Root/Overlay/OverlayCanvas/WeaponCraftPopups/WeaponPanelMessage",
     2,
     {"warningPanel"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/WeaponCraftPanel/NoteBook_Root/3D_Notebook/"
     "3D_Notebook01/Canvas/WeaponTreePanel/WeaponTreeLaptopPanel/ScreenArea/TreeArea",
     1,
     "DavePhone/Root/Overlay/OverlayCanvas/WeaponCraftPopups/NewWeaponPanel",
     1,
     {"newWeaponPanel"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/WeaponCraftPanel/CraftMenuPanel/Background/"
     "CraftPlanScroll",
     1,
     "DavePhone/Root/Overlay/OverlayCanvas/WeaponCraftPopups/NewWeaponPanel",
     1,
     {"newWeaponInfo"}},
    {"DavePhone/Root/Overlay/OverlayCanvas/WeaponCraftPopups/NewWeaponPanel",
     5,
     "DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/WeaponCraftPanel",
     1,
     {"OnPublishExcuteEvent", "m_PersistentCalls", "m_Calls", "[0]", "m_Target"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/MailPanel",
     1,
     "DavePhone/Root/Overlay/OverlayCanvas/MailContentPop",
     2,
     {"m_MailContentPopup"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/iDiverPanel/CommonBg/SelectedPanel/LevelUpPopup/"
     "Root",
     2,
     "",
     1,
     {"OnPublishExcuteEvent", "m_PersistentCalls", "m_Calls", "[1]", "m_Target"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/iDiverPanel/CommonBg/SelectedPanel/LevelUpPopup/"
     "Root",
     2,
     "",
     1,
     {"OnPublishExcuteEvent", "m_PersistentCalls", "m_Calls", "[2]", "m_Target"}},
    {"DavePhone/Root/Bone_Phone/Canvas/UIRoot/ContentsRoot/AlbumPanel/PhotoDetailPopup/DetailScroll",
     1,
     "DavePhone/Root/Overlay/OverlayCanvas/AlbumSystemPop",
     3,
     {"albumSystemPopup"}},
};
} // namespace PhoneApps
