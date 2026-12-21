/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   ServerPost.cpp                                     :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/21 13:32:15 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/21 13:32:26 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

#include "debug.hpp"
#include "http/HTTPException.hpp"
#include "server/Server.hpp"

/**
 * Extrae el único componente que puede llegar al directorio de subida.
 * @param requestPath Ruta de la petición, con la consulta ya separada.
 * @param locationPath Prefijo de la location seleccionada por el servidor.
 * @return Nombre del archivo, validado antes de construir la ruta en disco.
 * @throws HTTPException con estado 400 si falta el nombre o contiene caracteres inválidos.
 */
static std::string getUploadFilename(const std::string &requestPath, const std::string &locationPath)
{
	const size_t filenameStart = locationPath == "/" ? 1 : locationPath.size() + 1;
	if (requestPath.size() <= filenameStart)
		throw HTTPException(BAD_REQUEST, false);

	// La lista excluye separadores y escapes. El nombre siempre es un hijo directo.
	const std::string filename = requestPath.substr(filenameStart);
	const char *allowed = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
	if (filename[0] == '.' || filename[filename.size() - 1] == '.'
		|| filename.find_first_not_of(allowed) != std::string::npos)
		throw HTTPException(BAD_REQUEST, false);
	return filename;
}

/**
 * Escribe el cuerpo completo en un archivo regular, incluidos los bytes nulos.
 * @param fd Descriptor del archivo recién creado.
 * @param body Cuerpo ya procesado por el servidor.
 * @return true si se escribieron todos los bytes, incluido el caso de un cuerpo vacío.
 */
static bool writeUploadBody(int fd, const std::string &body)
{
	const size_t blockSize = 64 * 1024;
	size_t offset = 0;

	// Los archivos regulares están exentos de poll(). Seguimos desde donde write() terminó.
	while (offset < body.size())
	{
		const size_t count = std::min(blockSize, body.size() - offset);
		const ssize_t written = write(fd, body.data() + offset, count);
		// Un fallo o una escritura sin avance abortan la subida sin consultar errno.
		if (written <= 0)
			return false;
		offset += static_cast<size_t>(written);
	}
	return true;
}

/**
 * Atiende un POST permitido que no se ha delegado a CGI.
 * @param request Petición cuyo cuerpo ya se ha recibido y validado.
 * @param effectiveConfig Configuración con el destino de subida de la location, si existe.
 * @return 204 si la ruta no almacena archivos o 201 si se ha creado el archivo.
 * @throws HTTPException Si el nombre es inválido, ya existe o el guardado falla.
 */
HTTPResponse Server::handlePost(const HTTPRequest &request, const EffectiveConfig &effectiveConfig)
{
	// La location debe declarar upload_store para que el POST escriba en disco.
	const std::string &store = effectiveConfig.uploadStore;
	const HTTPStatus status = store.empty() ? NO_CONTENT : CREATED;
	HTTPResponse response;
	response.setStatusCode(status);
	response.setStatusMessage(getStatusMessage(status));
	if (store.empty())
		return response;
	response.setHeader("Content-Length", "0");

	// La URL aporta el nombre. El directorio lo fija la configuración del servidor.
	const std::string filename = getUploadFilename(request.getPath(), effectiveConfig.uploadLocationPath);
	std::string destination = store;
	if (destination[destination.size() - 1] != '/')
		destination += '/';
	destination += filename;

	// La creación exclusiva evita sobrescribir un destino existente o seguir un enlace final.
	const int fd = open(destination.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd == -1)
	{
		if (errno == EEXIST)
			throw HTTPException(CONFLICT, false);
		throw HTTPException(INTERNAL_SERVER_ERROR, false);
	}

	// El parser ya ha tratado Content-Length, chunked y el límite de tamaño.
	const bool bodyWritten = writeUploadBody(fd, request.getBody());
	const bool fileClosed = close(fd) == 0;
	if (!bodyWritten || !fileClosed)
	{
		// Retiramos el archivo recién creado para que una subida fallida pueda repetirse.
		if (std::remove(destination.c_str()) != 0)
			DEBUG_OUT << "No se pudo retirar el archivo de la subida fallida." << std::endl;
		throw HTTPException(INTERNAL_SERVER_ERROR, false);
	}
	return response;
}
