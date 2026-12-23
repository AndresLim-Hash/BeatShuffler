#pragma once

#include <functional>

namespace bs
{

/**
    Dejar a medias un trabajo largo del hilo de analisis. Quitar el plugin espera a que ese hilo acabe:
    si un analisis no se puede cortar, el DAW se queda congelado mientras tanto.

    Quien lanza el trabajo pone un Cancellation con su pregunta ("ya no hace falta?"), y los bucles largos
    llaman a check(), que lanza Cancelled si la respuesta es si. Nadie devuelve asi resultados a medias.
    parallelFor lo pasa a sus hilos. Sin un Cancellation puesto, check() no hace nada.

    La respuesta no puede volver a ser "no" despues de un "si".
*/
struct Cancelled {};

class Cancellation
{
public:
    using Question = std::function<bool()>;

    /** 'question' tiene que vivir mas que este objeto. nullptr: no se puede cancelar. */
    explicit Cancellation (const Question* question) : previous (current())   { current() = question; }
    ~Cancellation()                                                           { current() = previous; }

    Cancellation (const Cancellation&) = delete;
    Cancellation& operator= (const Cancellation&) = delete;

    /** La pregunta de este hilo, para pasarsela a otro. */
    static const Question*& current()
    {
        thread_local const Question* question = nullptr;
        return question;
    }

    static bool requested()
    {
        const auto* question = current();
        return question != nullptr && *question && (*question)();
    }

    static void check()
    {
        if (requested())
            throw Cancelled();
    }

private:
    const Question* const previous;
};

} // namespace bs
