#include "session/SessionManager.hpp"
#include "session/SessionIdGenerator.hpp"
#include "session/cookieUtils.hpp"
#include <cassert>
#include <fcntl.h>
#include <iostream>
#include <poll.h>

/** Comprueba el acceso al objeto gestionado y la independencia de una copia tras caducar. */
static void testSessionObjects()
{
	SessionManager sessions(2, 30);
	const SessionManager::Scope scope(NULL, 8080);
	const Session *first = sessions.create(scope, "primera", 100);
	assert(first && first->getId() == "primera");
	assert(first->getCreatedAt() == 100 && first->getLastActivity() == 100);
	Session copy(*first);

	assert(sessions.create(scope, "segunda", 110));
	assert(sessions.touch(scope, first->getId(), 105) == first);
	assert(first->getCreatedAt() == 100 && first->getLastActivity() == 110);
	const Session *third = sessions.create(scope, "tercera", 104);
	assert(third && third->getCreatedAt() == 104 && third->getLastActivity() == 110);
	assert(!sessions.touch(scope, first->getId(), 140));

	assert(copy.getId() == "primera" && copy.getLastActivity() == 100);
	copy.touch(120);
	assert(!copy.isExpired(149, 30) && copy.isExpired(150, 30));
}

/** Prueba la caducidad, la renovación y el orden de expulsión con un reloj controlado. */
static void testSessionLifecycle()
{
	SessionManager sessions(2, 30 * 60);
	const SessionManager::Scope a(NULL, 8080);
	const SessionManager::Scope b(NULL, 8081);

	assert(sessions.create(a, "primera", 100));
	assert(!sessions.create(b, "primera", 100));
	assert(!sessions.touch(b, "primera", 100));
	assert(sessions.create(a, "segunda", 150));
	assert(sessions.touch(a, "primera", 200));
	assert(sessions.create(a, "tercera", 250));
	assert(!sessions.touch(a, "segunda", 250));
	assert(sessions.create(b, "otra", 250));
	assert(sessions.touch(a, "primera", 1999));
	sessions.purgeExpired(2050);
	assert(!sessions.touch(a, "tercera", 2050));
	assert(!sessions.touch(b, "otra", 2050));
	assert(!sessions.touch(a, "primera", 3799));
	assert(sessions.create(a, "posterior", 3799));
}

/** Comprueba el formato de la cookie y el filtrado de nombres reservados. */
static void testCookieParsing()
{
	const std::string name = cookieUtils::sessionName(8080);
	const std::string id(SessionIdGenerator::ID_LENGTH, 'a');
	const std::string pair = name + "=" + id;
	assert(name == "WEBSERV_SID_8080");
	assert(cookieUtils::sessionId("theme=dark; \t" + pair, name) == id);
	assert(cookieUtils::sessionId(pair + "; " + pair, name).empty());
	assert(cookieUtils::sessionId(name + "; " + pair, name).empty());
	assert(cookieUtils::sessionId(name + "=roto", name).empty());
	assert(cookieUtils::sessionId(name + "=\"" + id + "\"", name).empty());
	assert(cookieUtils::sessionId("webserv_SID_8080=" + id, name).empty());
	assert(cookieUtils::withoutReservedCookies("a=1; " + pair + "; b=2") == "a=1; b=2");
	assert(cookieUtils::withoutReservedCookies(pair + "; WEBSERV_SID_8081=otro").empty());
	assert(cookieUtils::setsReservedCookie(" \t" + pair + "; Max-Age=0"));
	assert(!cookieUtils::setsReservedCookie("app=1; Path=/WEBSERV_SID_8080"));
	assert(cookieUtils::sessionHeader(name, id) == pair + "; Path=/; HttpOnly; SameSite=Lax");
}

/** Verifica la reserva y el cierre en exec de la fuente aleatoria del sistema. */
static void testIdSource()
{
	SessionIdGenerator source;
	assert(source.takeId().empty());
	assert(source.openSource());
	assert(fcntl(source.getFd(), F_GETFD) & FD_CLOEXEC);
	struct pollfd fd = {source.getFd(), POLLIN, 0};
	assert(poll(&fd, 1, 1000) == 1 && (fd.revents & POLLIN));
	assert(source.refill());
	const std::string first = source.takeId();
	assert(first.size() == SessionIdGenerator::ID_LENGTH);
	assert(first.find_first_not_of("0123456789abcdef") == std::string::npos);
	assert(source.hasId() && source.takeId() != first);
	source.closeSource();
	assert(source.getFd() == -1 && source.takeId().empty());
}

/** Ejecuta las pruebas unitarias del módulo de sesiones. */
int main()
{
	testSessionObjects();
	testSessionLifecycle();
	testCookieParsing();
	testIdSource();
	std::cout << "Pruebas unitarias de sesiones superadas." << std::endl;
	return 0;
}
