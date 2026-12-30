/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   SessionManager.hpp                                 :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:39:28 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:39:31 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef SESSION_MANAGER_HPP
#define SESSION_MANAGER_HPP

#include "session/Session.hpp"
#include <list>
#include <map>
#include <utility>

class Config;

class SessionManager
{
public:
	struct Scope
	{
		const Config *config;
		int port;

		Scope(const Config *serverConfig, int listenPort);
		bool operator<(const Scope &other) const;
	};

	SessionManager(size_t capacity, double idleSeconds);
	// El gestor conserva la propiedad del objeto hasta que elimina la sesión.
	const Session *touch(const Scope &scope, std::string id, std::time_t now);
	const Session *create(const Scope &scope, std::string id, std::time_t now);
	void purgeExpired(std::time_t now);

private:
	typedef std::list<Session> SessionList;
	typedef std::map<Scope, SessionList> ScopedSessions;
	typedef std::map<std::string, std::pair<SessionList *, SessionList::iterator> > SessionIndex;

	ScopedSessions _scopes;
	SessionIndex _index;
	size_t _capacity;
	double _idleSeconds;

	SessionManager(const SessionManager &other);
	SessionManager &operator=(const SessionManager &other);
	void removeOldest(SessionList &sessions);
	void purgeScope(SessionList &sessions, std::time_t now);
};

#endif
