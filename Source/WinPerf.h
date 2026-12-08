#pragma once
/** Windows scheduling help for laptops with P-cores + E-cores (Intel 12th gen and later) and power-saving CPUs.
    All functions do nothing on other systems. */
namespace winperf
{
    /** The DJ app: above-normal priority and no power throttling (Windows would otherwise park it on E-cores / slow it). */
    void boostProcess();
    /** Background work (stem separation): below-normal priority, allowed onto efficiency cores. */
    void backgroundProcess();
    /** Call at the top of the audio callback: registers that thread with MMCSS "Pro Audio" once. */
    void proAudioThread();
}
