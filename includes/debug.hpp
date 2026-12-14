#ifndef DEBUG_HPP
#define DEBUG_HPP

#include <cstdlib>
#include <iostream>
#include <streambuf>

/*
 * Logs de depuracion.
 *
 * Por defecto no se muestra nada: los mensajes de depuracion se escriben en
 * DEBUG_OUT, que descarta la salida. Para verlos, arrancar el servidor con la
 * variable de entorno WEBSERV_DEBUG definida:
 *
 *     WEBSERV_DEBUG=1 ./webserv webserv.conf
 */
namespace debug
{
	class NullBuffer : public std::streambuf
	{
	protected:
		int overflow(int c)
		{
			return c;
		}
	};

	inline bool enabled()
	{
		static const bool value = (std::getenv("WEBSERV_DEBUG") != NULL);
		return value;
	}

	inline std::ostream &out()
	{
		static NullBuffer nullBuffer;
		static std::ostream nullStream(&nullBuffer);
		return enabled() ? std::cout : nullStream;
	}
}

#define DEBUG_OUT ::debug::out()

#endif
