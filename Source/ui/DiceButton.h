#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace bs
{

/**
    El dado: un cubo 3D. Clic: tirada directa. Mayus + clic o mantener pulsado:
    propuestas. Al tirar rueda con fisica sencilla (giro que se frena y rebotes)
    y se asienta en una cara.
*/
class DiceButton : public juce::Component,
                   public juce::SettableTooltipClient,
                   private juce::Timer
{
public:
    DiceButton();

    std::function<void()> onRoll;
    std::function<void()> onCandidates;

    /** Lanza la animacion (tambien la usa Evolucionar). */
    void animateRoll();
    bool isRolling() const noexcept   { return rolling; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override  { repaint(); }
    void mouseExit (const juce::MouseEvent&) override   { repaint(); }

    struct Quat
    {
        double w = 1.0, x = 0.0, y = 0.0, z = 0.0;
        static Quat axisAngle (double ax, double ay, double az, double angle);
        Quat operator* (const Quat& o) const;
        Quat normalised() const;
        void rotate (double& vx, double& vy, double& vz) const;
        static Quat slerp (Quat a, Quat b, double t);
        double dot (const Quat& o) const   { return w * o.w + x * o.x + y * o.y + z * o.z; }
    };

private:
    void timerCallback() override;
    static Quat restPose (int face, int spin);

    Quat orientation;
    double spinX = 0.0, spinY = 0.0, spinZ = 0.0;   // velocidad angular (rad/s)
    double rollTime = 0.0;
    Quat settleFrom, settleTo;
    bool settling = false, rolling = false;
    float height = 0.0f;                              // altura del rebote (0..1)
    int face = 5;
    juce::uint32 pressTime = 0, lastFrame = 0;
    bool pressed = false, longPressFired = false;
    juce::Random random;
};

} // namespace bs
