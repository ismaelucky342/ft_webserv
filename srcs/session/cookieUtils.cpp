/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   cookieUtils.cpp                                    :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:57:07 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:57:09 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "session/cookieUtils.hpp"
#include "session/SessionIdGenerator.hpp"
#include "stringUtils.hpp"
#include <sstream>

namespace
{
	const char SESSION_PREFIX[] = "WEBSERV_SID_";

	/** Extrae el nombre de un par cookie, aunque falte el signo igual. */
	std::string cookieName(const std::string &pair)
	{
		return stringUtils::trim(pair.substr(0, pair.find('=')));
	}

	/** Indica si el nombre pertenece al prefijo reservado por Webserv. */
	bool isReserved(const std::string &name)
	{
		return name.compare(0, sizeof(SESSION_PREFIX) - 1, SESSION_PREFIX) == 0;
	}
}

/** Devuelve el nombre de la cookie de sesión para el puerto local indicado. */
std::string cookieUtils::sessionName(int port)
{
	std::ostringstream name;
	name << SESSION_PREFIX << port;
	return name.str();
}

/** Devuelve el ID si hay una única cookie con ese nombre y formato válido. */
std::string cookieUtils::sessionId(const std::string &cookies, const std::string &name)
{
	std::string id;
	std::istringstream pairs(cookies);
	std::string pair;
	while (std::getline(pairs, pair, ';'))
	{
		if (cookieName(pair) != name)
			continue;
		size_t equal = pair.find('=');
		if (!id.empty() || equal == std::string::npos)
			return std::string();
		id = stringUtils::trim(pair.substr(equal + 1));
		if (id.size() != SessionIdGenerator::ID_LENGTH ||
			id.find_first_not_of("0123456789abcdef") != std::string::npos)
			return std::string();
	}
	return id;
}

/** Construye el valor de Set-Cookie para un nombre e ID generados por Webserv. */
std::string cookieUtils::sessionHeader(const std::string &name, const std::string &id)
{
	return name + "=" + id + "; Path=/; HttpOnly; SameSite=Lax";
}

/** Devuelve las cookies de aplicación conservando su orden y excluyendo las reservadas. */
std::string cookieUtils::withoutReservedCookies(const std::string &cookies)
{
	std::istringstream pairs(cookies);
	std::string pair;
	std::string result;
	bool filtered = false;
	while (std::getline(pairs, pair, ';'))
	{
		pair = stringUtils::trim(pair);
		if (isReserved(cookieName(pair)))
			filtered = true;
		else if (!pair.empty())
		{
			if (!result.empty())
				result += "; ";
			result += pair;
		}
	}
	return filtered ? result : cookies;
}

/** Indica si un valor de Set-Cookie intenta escribir una cookie reservada. */
bool cookieUtils::setsReservedCookie(const std::string &header)
{
	return isReserved(cookieName(header.substr(0, header.find(';'))));
}
