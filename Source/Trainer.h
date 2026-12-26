#pragma once
#include "ProcStatus.h"

class Trainer final : public std::enable_shared_from_this<Trainer> {
public:
    Trainer(std::shared_ptr<Memory> memory);
    void StartHeartbeat(HWND window, UINT message);
    bool HeartbeatActive() const { return _threadActive; }
    void StopHeartbeat() { _threadActive = false; }
    ~Trainer();

    int GetActivePanel();
    struct EntityData {
        std::vector<float> position;
        std::vector<float> startPoint;
        std::string name;
        std::string type;
        std::string state;
        __int64 entity = 0;
        int id = 0;
        bool solved = false;
    };
    std::shared_ptr<EntityData> GetEntityData(int id);
    struct VideoData {
        std::string fileName;
        int nextUnusedIdIdx = 0;
        int numUnusedIds = 0;
        int videoDrySoundId = 0;
        int videoDrySoundIdIdx = 0;
        int currentFrame = 0;
        int totalFrames = 0;
    };
    VideoData GetVideoData();
    void ShowMissingPanels();
    void ShowNearbyEntities();
    std::vector<std::shared_ptr<Trainer::EntityData>> GetNearbyEntities(float distance = 4.0f);
    void ExportEntities();
    void SnapToPoint(const std::vector<float>& point);
    void DisableDistanceGating();
    void OpenNearbyDoors();

    bool GetNoclip();
    float GetNoclipSpeed();
    std::vector<float> GetPlayerPos();
    std::vector<float> GetCameraPos();
    std::vector<float> GetCameraAng();
    float GetFov();
    bool CanSave();
    float GetSprintSpeed();
    bool GetInfiniteChallenge();
    bool GetConsoleOpen();
    bool GetMainMenuState();
    bool GetRandomDoorsPractice();
    bool GetEPOverlay();
    bool GetEPOverlayMinSize();
    bool IsAimingPhiClamped();
    std::string GetOccludingMesh();

    void SetNoclip(bool enable);
    void SetNoclipSpeed(float speed);
    void SetPlayerPos(const std::vector<float>& pos);
    void SetCameraPos(const std::vector<float>& pos);
    void SetCameraAng(const std::vector<float>& ang);
    void SetFov(double fov);
    void SetCanSave(bool canSave);
    void SetSprintSpeed(float speed);
    void SetInfiniteChallenge(bool enable);
    void SetConsoleOpen(bool enable);
    bool SaveCampaign();
    void SetMainMenuColor(bool enable);
    void SetMainMenuState(bool open);
    void SetRandomDoorsPractice(bool enable);
    void SetChallengePillarsPractice(bool enable);
    void SetEPOverlay(bool enable);
    void SetEPOverlayMinSize(bool enable);
    void ClampAimingPhi(bool clamp);
    void ReportOccludingEntity(bool enable);

private:
    ProcStatus Heartbeat();
    void OnGameStart();

    std::shared_ptr<Memory> _memory;
    bool _threadActive = false;
    std::thread _thread;
    bool _firstHeartbeat = true;

#ifdef NDEBUG
    static constexpr std::chrono::milliseconds s_heartbeat = std::chrono::milliseconds(100);
#else // Induce more stress in debug, to catch errors more easily.
    static constexpr std::chrono::milliseconds s_heartbeat = std::chrono::milliseconds(100);
#endif

    // Relative to globals
    __int64 _globals = 0; // globals
    __int64 _previousEntityManager = 0; // globals.entity_manager
    __int64 _noclipSpeed = 0; // globals.free_camera_speed
    __int64 _debugMode = 0; // globals.debug_mode
    __int64 _walkAcceleration = 0; // globals.walk_acceleration
    __int64 _walkDeceleration = 0; // globals.walk_deceleration
    std::vector<__int64> _consoleWindowYB; // globals.console.window_y_b
    std::vector<__int64> _consoleOpenTarget; // globals.console.open_t_target
    std::vector<__int64> _activePanelOffsets; // globals.gesture_handler.pattern_manager.gesture_id
    __int64 _campaignState = 0; // globals.campaign_state
    __int64 _noclipEnabled = 0; // globals.camera_mode
    __int64 _wantCampaignSave = 0; // globals.want_campaign_save

    // Other global statics
    __int64 _cameraPos = 0; // camera_position
    __int64 _cameraAng = 0; // aiming_theta, aiming_phi
    __int64 _fovCurrent = 0; // Unnamed global, the scan targets init_scripted_stuff()
    __int64 _runSpeed = 0; // RUN_SPEED
    __int64 _showPatternStatus = 0; // show_pattern_status
    __int64 _menuOpenTarget = 0; // menu_open_t_target
    __int64 _binkInfoData = 0; // all_bink_infos

    // Entity offsets
    int _solvedTargetOffset = 0; // Entity_Machine_Panel.solved_t_target
    __int64 _recordPlayerUpdate = 0; // Entity_Record_Player.play_state
    int _epNameOffset = 0; // Entity_Pattern_Point.pattern_name
    int _unusedIdsOffset = 0; // Entity_Manager.unused_ids
    int _loadCountOffset = 0; // Entity_Manager.load_count

    // Function pointers
    __int64 _doorOpen = 0; // Entity_Door::open(), somewhere in the middle
    __int64 _doorOpenStart = 0; // Entity_Door::open()
    __int64 _doorClose = 0; // Entity_Door::close()
    __int64 _powerOn = 0; // Entity_Machine_Panel::power_on()
    __int64 _mainMenuColor = 0; // draw_menu_general()
    __int64 _drawPatternManager = 0; // draw_pattern_manager()
    __int64 _testSingleRay = 0; // test_single_ray_for_pattern_occlusion_including_water_bounce(), after raycast_against_entities

    void GetPanelData(const std::shared_ptr<Trainer::EntityData>& data);
    void GetEPData(const std::shared_ptr<Trainer::EntityData>& data);
    void GetDoorData(const std::shared_ptr<Trainer::EntityData>& data);
    struct Traced_Edge {
        int index_a;
        int index_b;
        int id_a;
        int id_b;
        float t;
        float t_highest;
        float position_a[3];
        float position_b[3];
        int flags;
    };
};
