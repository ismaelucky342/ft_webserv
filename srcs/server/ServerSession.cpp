/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   ServerSession.cpp                                  :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:38:57 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:40:50 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "server/Server.hpp"
#include "session/cookieUtils.hpp"
#include <iostream>

/**
 * Copia en el cliente el ID de la sesión resuelta para su servidor virtual y puerto.
 * Devuelve false si queda en espera de bytes aleatorios. Si la fuente falla, lanza 503.
 */
bool Server::resolveSession(Client &client)
{
	const int port = client.getServerSocket().getListen().getPort();
	const SessionManager::Scope scope(client.getConfig(), port);
	const std::string name = cookieUtils::sessionName(port);
	const std::string id = cookieUtils::sessionId(client.getRequest().getHeader("Cookie"), name);
	const std::time_t now = std::time(NULL);
	const Session *session = _sessions.touch(scope, id, now);
	if (session)
	{
		client.setSession(session->getId(), std::string());
		return true;
	}

	for (int attempt = 0; attempt < 4; ++attempt)
	{
		if (_sessionIds.getFd() == -1)
			break;
		if (!_sessionIds.hasId())
		{
			_waitingForSession.insert(client.getFd());
			setPollEvent(client.getFd(), 0);
			setPollEvent(_sessionIds.getFd(), POLLIN);
			return false;
		}

		const std::string newId = _sessionIds.takeId();
		if (newId == id)
			continue;
		session = _sessions.create(scope, newId, now);
		if (session)
		{
			client.setSession(session->getId(), cookieUtils::sessionHeader(name, session->getId()));
			return true;
		}
	}
	throw HTTPException(SERVICE_UNAVAILABLE, false);
}

/**
 * Atiende la fuente aleatoria según los eventos de poll y reanuda las peticiones pendientes.
 * Una avería retira el descriptor y permite que las sesiones ya existentes sigan funcionando.
 */
void Server::handleSessionSourceEvent(short events)
{
	const int fd = _sessionIds.getFd();
	if ((events & (POLLERR | POLLHUP | POLLNVAL)) ||
		((events & POLLIN) && !_waitingForSession.empty() && !_sessionIds.refill()))
	{
		std::cerr << "Fuente aleatoria de sesiones no disponible" << std::endl;
		removePollFd(fd);
		_sessionIds.closeSource();
	}

	while (!_waitingForSession.empty() && (_sessionIds.hasId() || _sessionIds.getFd() == -1))
	{
		std::set<int>::iterator next = _waitingForSession.begin();
		const int clientFd = *next;
		_waitingForSession.erase(next);
		processReadyRequest(getClient(clientFd));
	}

	if (_sessionIds.getFd() != -1 && _waitingForSession.empty())
		setPollEvent(fd, 0);
}
