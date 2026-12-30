/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   SessionManager.cpp                                 :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:57:17 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:57:26 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "session/SessionManager.hpp"
#include <algorithm>
#include <functional>

/** Identifica un almacén mediante su configuración estable y su puerto de escucha. */
SessionManager::Scope::Scope(const Config *serverConfig, int listenPort)
	: config(serverConfig), port(listenPort)
{
}

/** Ordena ámbitos por identidad de configuración y, en caso de empate, por puerto. */
bool SessionManager::Scope::operator<(const Scope &other) const
{
	if (config != other.config)
		return std::less<const Config *>()(config, other.config);
	return port < other.port;
}

/** Configura el máximo de sesiones por ámbito y el tiempo de inactividad en segundos. */
SessionManager::SessionManager(size_t capacity, double idleSeconds)
	: _capacity(capacity), _idleSeconds(idleSeconds)
{
}

/** Elimina la sesión menos reciente de una lista no vacía y de su índice. */
void SessionManager::removeOldest(SessionList &sessions)
{
	_index.erase(sessions.front().getId());
	sessions.pop_front();
}

/** Retira sesiones que hayan alcanzado su plazo de inactividad a la hora indicada. */
void SessionManager::purgeScope(SessionList &sessions, std::time_t now)
{
	while (!sessions.empty() && sessions.front().isExpired(now, _idleSeconds))
		removeOldest(sessions);
}

/** Retira las sesiones caducadas de todos los ámbitos a la hora indicada. */
void SessionManager::purgeExpired(std::time_t now)
{
	for (ScopedSessions::iterator it = _scopes.begin(); it != _scopes.end(); ++it)
		purgeScope(it->second, now);
}

/**
 * Renueva a la hora indicada la sesión del ámbito e ID dados y devuelve el objeto.
 * Devuelve NULL si la sesión falta, caducó o pertenece a otro ámbito.
 */
const Session *SessionManager::touch(const Scope &scope, std::string id, std::time_t now)
{
	ScopedSessions::iterator owner = _scopes.find(scope);
	if (owner == _scopes.end() || id.empty())
		return NULL;
	SessionList &sessions = owner->second;
	purgeScope(sessions, now);

	SessionIndex::iterator entry = _index.find(id);
	if (entry == _index.end() || entry->second.first != &sessions)
		return NULL;

	SessionList::iterator session = entry->second.second;
	// Conserva el orden de caducidad si el reloj del sistema retrocede.
	session->touch(std::max(now, sessions.back().getLastActivity()));
	sessions.splice(sessions.end(), sessions, session);
	return &*session;
}

/**
 * Registra el ID en su ámbito a la hora indicada y devuelve la sesión creada.
 * Devuelve NULL ante una colisión, un ID vacío o un almacén sin capacidad.
 */
const Session *SessionManager::create(const Scope &scope, std::string id, std::time_t now)
{
	if (id.empty() || _capacity == 0)
		return NULL;
	SessionList &sessions = _scopes[scope];
	purgeScope(sessions, now);
	if (_index.find(id) != _index.end())
		return NULL;

	Session session(id, now);
	if (!sessions.empty())
		session.touch(sessions.back().getLastActivity());
	sessions.push_back(session);
	SessionList::iterator inserted = sessions.end();
	--inserted;
	try
	{
		_index.insert(std::make_pair(id, std::make_pair(&sessions, inserted)));
	}
	catch (...)
	{
		sessions.pop_back();
		throw;
	}
	if (sessions.size() > _capacity)
		removeOldest(sessions);
	return &*inserted;
}
