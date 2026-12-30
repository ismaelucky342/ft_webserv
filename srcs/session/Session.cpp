#include "session/Session.hpp"

/** Crea una sesión con el ID indicado y fija su primera actividad en la hora de creación. */
Session::Session(const std::string &id, std::time_t now)
	: _id(id), _createdAt(now), _lastActivity(now)
{
}

/** Devuelve el identificador de la sesión. */
const std::string &Session::getId() const
{
	return _id;
}

/** Devuelve la hora a la que se creó la sesión. */
std::time_t Session::getCreatedAt() const
{
	return _createdAt;
}

/** Devuelve la hora de la última actividad registrada. */
std::time_t Session::getLastActivity() const
{
	return _lastActivity;
}

/** Registra actividad a la hora indicada y conserva la anterior si el reloj retrocede. */
void Session::touch(std::time_t now)
{
	if (now > _lastActivity)
		_lastActivity = now;
}

/** Indica si a la hora dada se ha alcanzado el límite de inactividad en segundos. */
bool Session::isExpired(std::time_t now, double idleSeconds) const
{
	return std::difftime(now, _lastActivity) >= idleSeconds;
}
