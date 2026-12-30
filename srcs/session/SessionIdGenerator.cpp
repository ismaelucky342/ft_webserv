/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   SessionIdGenerator.cpp                             :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:57:13 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:57:15 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "session/SessionIdGenerator.hpp"
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

/** Inicializa el generador con su reserva de bytes vacía. */
SessionIdGenerator::SessionIdGenerator() : _fd(-1), _offset(0), _end(0)
{
}

/** Libera el descriptor de la fuente aleatoria. */
SessionIdGenerator::~SessionIdGenerator()
{
	closeSource();
}

/** Abre la fuente del sistema sin bloquear ni dejar el descriptor abierto tras execve. */
bool SessionIdGenerator::openSource()
{
	if (_fd != -1)
		return true;
	_fd = open("/dev/urandom", O_RDONLY | O_NONBLOCK);
	if (_fd != -1 && fcntl(_fd, F_SETFD, FD_CLOEXEC) == -1)
		closeSource();
	return _fd != -1;
}

/** Cierra la fuente y descarta los bytes pendientes. */
void SessionIdGenerator::closeSource()
{
	if (_fd != -1)
		close(_fd);
	_fd = -1;
	_offset = 0;
	_end = 0;
}

/** Devuelve el descriptor que vigila poll, o -1 si la fuente no está disponible. */
int SessionIdGenerator::getFd() const
{
	return _fd;
}

/** Indica si la reserva contiene un ID completo. */
bool SessionIdGenerator::hasId() const
{
	return _end - _offset >= ID_BYTES;
}

/**
 * Lee un bloque tras recibir POLLIN y conserva los bytes de una lectura corta.
 * Devuelve false si la fuente no entrega datos.
 */
bool SessionIdGenerator::refill()
{
	if (hasId())
		return true;
	_end -= _offset;
	std::memmove(_buffer, _buffer + _offset, _end);
	_offset = 0;
	ssize_t bytes = read(_fd, _buffer + _end, sizeof(_buffer) - _end);
	if (bytes <= 0)
		return false;
	_end += bytes;
	return true;
}

/** Consume 32 bytes de la reserva y devuelve su representación hexadecimal o una cadena vacía. */
std::string SessionIdGenerator::takeId()
{
	if (!hasId())
		return std::string();
	static const char hex[] = "0123456789abcdef";
	std::string id(ID_LENGTH, '0');
	for (size_t i = 0; i < ID_BYTES; ++i)
	{
		unsigned char byte = _buffer[_offset + i];
		id[2 * i] = hex[byte >> 4];
		id[2 * i + 1] = hex[byte & 15];
	}
	_offset += ID_BYTES;
	return id;
}
