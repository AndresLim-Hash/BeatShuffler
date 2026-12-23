#pragma once

#include "dsp/UserData.h"
#include <cstdlib>

/** Lo primero en el main de una comprobacion que crea el plugin o su ventana: los ajustes y las
    correcciones van a una carpeta suya, vacia, y se borran al acabar. Si BEATSHUFFLER_DATOS ya
    senala una carpeta, se usa esa y no se borra (para probar con unos datos concretos). */
struct OwnUserData
{
    OwnUserData()
        : given (bs::userDataOverride()),
          folder (given != juce::File() ? given
                                        : juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("bs_datos_prueba", {}, false))
    {
        folder.createDirectory();
       #if JUCE_WINDOWS
        _putenv_s ("BEATSHUFFLER_DATOS", folder.getFullPathName().toRawUTF8());
       #else
        setenv ("BEATSHUFFLER_DATOS", folder.getFullPathName().toRawUTF8(), 1);
       #endif
    }

    ~OwnUserData()
    {
        if (given == juce::File())
            folder.deleteRecursively();
    }

    const juce::File given, folder;
};
