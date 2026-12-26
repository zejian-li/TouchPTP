#pragma once
// DISPLAYCONFIG_ROTATION values 1..4 describe clockwise content rotation.
// Cache the observed angle. At the driver boundary convert it once to the
// opposite quarter-turn command, as verified with the 3.3.1 controller.
// A zero reading means there is no reliable observation of a built-in panel.
inline bool validRotation(unsigned value) {return value>=1 && value<=4;}
inline unsigned readPanelRotation() {
    // Only the UI thread enters here. Fixed bounds avoid allocations on a
    // display change. A larger topology keeps the last known orientation.
    static DISPLAYCONFIG_PATH_INFO paths[64];
    static DISPLAYCONFIG_MODE_INFO modes[256];
    UINT32 pathCount=64,modeCount=256;
    if(QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS,&pathCount,paths,&modeCount,modes,nullptr)
        !=ERROR_SUCCESS || pathCount>64) return 0;
    unsigned angle=0;
    for(UINT32 i=0;i<pathCount;++i) {
        const auto& path=paths[i];
        if(!(path.flags&DISPLAYCONFIG_PATH_ACTIVE) || !path.targetInfo.targetAvailable) continue;
        switch(path.targetInfo.outputTechnology) {
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED:
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED:break;
        default:continue;
        }
        const unsigned r=static_cast<unsigned>(path.targetInfo.rotation);
        if(!validRotation(r) || (angle && r!=angle)) return 0;
        angle=r;
    }
    return angle;
}

struct PanelRotation {
    unsigned preference=0, remembered=0, sent=0;
    bool observing=false;

    void restore(unsigned choice,unsigned last) {
        preference=validRotation(choice) ? choice : 0;
        remembered=validRotation(last) ? last : 0;
        sent=0;
        observing=false;
    }
    unsigned automatic() const {return remembered ? remembered : 1;}
    unsigned requested() const {return preference ? preference : automatic();}
    void observe() {
        const auto value=readPanelRotation();
        observing=value!=0;
        if(!value || remembered==value) return;
        remembered=value;
        cacheRotation(value);
    }
    DWORD requestCode() const {
        switch(requested()) {
        case 2:return IOCTL_TP_ROTATE_270;
        case 3:return IOCTL_TP_ROTATE_180;
        case 4:return IOCTL_TP_ROTATE_90;
        default:return IOCTL_TP_ROTATE_0;
        }
    }
};
