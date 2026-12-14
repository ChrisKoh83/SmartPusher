#ifndef SystemManager_h
#define SystemManager_h

#include <ButtonManager.h>

class SystemManager_
{
private:
    SystemManager_() = default;

public:
    static SystemManager_ &getInstance();
    void setup();
    void tick();
    void show();
    void clear();
    void renderMessageScreen();
    void renderImageScreen();
    void renderButtonScreen();
    void renderClockScreen();
    void drawtext(uint8_t x, uint8_t y, String text);
    void ShowButtonScreen(uint8_t btn, const char *type);
    void setBrightness(uint8_t val);
    void ShowMessage(String msg);
    void ShowImage(String msg);
    const char *getValue(const char *name);
    boolean getBool(const char *name);
    int getInt(const char *name);
    String getString(const char *name);
    void setButtonLabel(uint8_t idx, const String &lbl);
    const char *getButtonLabel(uint8_t idx);
    void loadButtonLabels();
    void startTimer(uint32_t secs);
    void stopTimer();
    void renderTimerScreen(unsigned long sec);
};

extern SystemManager_ &SystemManager;

#endif