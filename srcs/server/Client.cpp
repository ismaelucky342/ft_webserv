/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   Client.cpp                                         :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/07/15 12:42:34 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/30 21:03:55 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include <iostream>
#include "server/Client.hpp"
#include "debug.hpp"
#include "colors.hpp"

/**
 * Constructor for the Client class.
 * 
 * @param clientFd The file descriptor for the client socket.
 * @param remoteAddr The IP address of the client, as text.
 * @param serverSocket The server socket to which the client is connected.
 */
Client::Client(int clientFd, const std::string &remoteAddr, ServerSocket &serverSocket)
	: _fd(clientFd), _remoteAddr(remoteAddr), _serverSocket(serverSocket), _keepAlive(false), _lastActivity(time(NULL)),
		_bytesSent(0), _fileFd(-1), _fileBytesRemaining(0), _config(NULL)
{
	DEBUG_OUT << BOLD_GREEN << "Client constructor called " << this << RESET << std::endl;
}

/**
 * Copia el estado de other al insertar el cliente en el mapa de Server.
 * El descriptor sigue bajo el control de Server y ambas copias referencian el mismo socket.
 */
Client::Client(const Client &other)
	: _fd(other._fd), _remoteAddr(other._remoteAddr), _serverSocket(other._serverSocket), _recvBuffer(other._recvBuffer), _keepAlive(other._keepAlive),
	  _lastActivity(other._lastActivity), _sendBuffer(other._sendBuffer), _bytesSent(other._bytesSent),
	   _fileFd(other._fileFd), _fileBytesRemaining(other._fileBytesRemaining), _request(other._request),
	   _config(other._config), _sessionId(other._sessionId), _sessionCookie(other._sessionCookie)
{
	DEBUG_OUT << BOLD_GREEN << "Client copy constructor called " << this << " from " << &other << RESET << std::endl;
}

// /**
//  * Assignment operator for the Client class.
//  * 
//  * @param other The Client object to assign from.
//  * @return A reference to the assigned Client object.
//  */
// Client &Client::operator=(const Client &other)
// {
// 	if (this != &other)
// 	{
// 		_fd = other._fd;
// 		_serverSocket = other._serverSocket;
// 		_recvBuffer = other._recvBuffer;
// 		_lastActivity = other._lastActivity;
// 		_sendBuffer = other._sendBuffer;
// 		_bytesSent = other._bytesSent;
// 		_keepAlive = other._keepAlive;
// 		_request = other._request;
// 	}
// 	DEBUG_OUT << BOLD_GREEN << "Client assignment operator called" << this << " from " << &other << RESET << std::endl;
// 	return *this;
// }

/**
 * Destructor for the Client class.
 */
Client::~Client()
{
	DEBUG_OUT << BOLD_RED << "Client destructor called "  << this << RESET << std::endl;
}

/**
 * Get the file descriptor for the client socket.
 * 
 * @return The file descriptor for the client socket.
 */
int Client::getFd() const
{
	return _fd;
}

/**
 * Gets the IP address of the client.
 * 
 * @return The IP address as text.
 */
const std::string &Client::getRemoteAddr() const
{
	return _remoteAddr;
}

/**
 * Get the server socket for the client.
 * 
 * @return A reference to the server socket.
 */
ServerSocket &Client::getServerSocket() const
{
	return _serverSocket;
}

/**
 * Get the receive buffer for the client.
 * 
 * @return A reference to the receive buffer string.
 */
std::string &Client::getRecvBuffer()
{
	return _recvBuffer;
}

/**
 * Get the receive buffer for the client (const version).
 * 
 * @return A const reference to the receive buffer string.
 */
const std::string &Client::getRecvBuffer() const
{
	return _recvBuffer;
}

/**
 * Get the send buffer for the client.
 * 
 * @return A reference to the send buffer string.
 */
std::string &Client::getSendBuffer()
{
	return _sendBuffer;
}

/**
 * Get the send buffer for the client (const version).
 * 
 * @return A const reference to the send buffer string.
 */
const std::string &Client::getSendBuffer() const
{
	return _sendBuffer;
}

/**
 * Get the number of bytes sent to the client.
 * 
 * @return The number of bytes sent to the client.
 */
size_t Client::getBytesSent() const
{
	return _bytesSent;
}

/**
 * Get the file descriptor for the file being sent to the client.
 * 
 * @return The file descriptor for the file being sent to the client.
 */
int Client::getFileFd() const
{
	return _fileFd;
}

/**
 * Get the number of bytes remaining to be sent for the file being sent to the client.
 * 
 * @return The number of bytes remaining to be sent for the file being sent to the client.
 */
size_t Client::getFileBytesRemaining() const
{
	return _fileBytesRemaining;
}

/**
 * Check if the client connection should be kept alive.
 * 
 * @return True if the connection should be kept alive, false otherwise.
 */
bool Client::isKeepAlive() const
{
	return _keepAlive;
}

/**
 * Get the last activity time for the client.
 * 
 * @return The last activity time.
 */
time_t Client::getLastActivity() const
{
	return _lastActivity;
}

/**
 * Get the HTTPRequest object for the client.
 * 
 * @return A reference to the HTTPRequest object.
 */
HTTPRequest &Client::getRequest()
{
	return _request;
}

/**
 * Get the HTTPRequest object for the client (const version).
 * 
 * @return A const reference to the HTTPRequest object.
 */
const HTTPRequest &Client::getRequest() const
{
	return _request;
}

/**
 * Devuelve la configuración de la petición completa en curso, o NULL si aún no se ha guardado.
 */
const Config *Client::getConfig() const
{
	return _config;
}

/**
 * Guarda la configuración de la petición para el despacho y los errores diferidos.
 */
void Client::setConfig(const Config *config)
{
	_config = config;
}

/** Devuelve el ID resuelto para esta petición, o una cadena vacía antes de resolverlo. */
const std::string &Client::getSessionId() const
{
	return _sessionId;
}

/** Devuelve el valor de Set-Cookie si se ha creado una sesión para esta petición. */
const std::string &Client::getSessionCookie() const
{
	return _sessionCookie;
}

/** Asocia el ID y el valor opcional de Set-Cookie a la petición actual. */
void Client::setSession(const std::string &id, const std::string &cookie)
{
	_sessionId = id;
	_sessionCookie = cookie;
}

/**
 * Set whether the client connection should be kept alive.
 * 
 * @param keepAlive True to keep the connection alive, false otherwise.
 */
void Client::setKeepAlive(bool keepAlive)
{
	_keepAlive = keepAlive;
}

/**
 * Set the last activity time for the client.
 * 
 * @param lastActivity The last activity time.
 */
void Client::setLastActivity(time_t lastActivity)
{
	_lastActivity = lastActivity;
}

/**
 * Add bytes to the count of bytes sent to the client.
 * 
 * @param bytes The number of bytes to add.
 */
void Client::addBytesSent(size_t bytes)
{
	_bytesSent += bytes;
}

/**
 * Reset the count of bytes sent to the client.
 */
void Client::resetBytesSent()
{
	_bytesSent = 0;
}

/**
 * Subtract bytes from the count of bytes remaining to be sent for the file being sent to the client.
 * 
 * @param bytes The number of bytes to subtract.
 */
void Client::subtractFileBytesRemaining(size_t bytes)
{
	if (_fileBytesRemaining >= bytes)
		_fileBytesRemaining -= bytes;
	else
		_fileBytesRemaining = 0;
}
/**
 * Clear the receive buffer for the client.
 */
void Client::clearRecvBuffer()
{
	_recvBuffer.clear();
}

/**
 * Clear the send buffer for the client.
 */
void Client::clearSendBuffer()
{
	_sendBuffer.clear();
}

/**
 * Clear the HTTPRequest object for the client.
 */
void Client::clearRequest()
{
	// Truco del swap para liberar la memoria del body:
	// "_request = HTTPRequest()" deja _body vacio (tamaño 0), pero el string conserva
	// el bloque que tenia reservado (ej: 64 MB tras un upload grande), y con keep-alive
	// seguiria ocupado hasta cerrar la conexion.
	// Con el swap, emptyBody se queda con ese bloque y _body con una cadena vacia.
	// Al salir de la funcion, emptyBody se destruye y el bloque se libera.
	std::string emptyBody;
	_request.swapBody(emptyBody);
	_request = HTTPRequest();
}

/**
 * Limpia el estado de la petición y respuesta para reutilizar la conexión.
 * La sesión guardada en Server conserva su ciclo de vida independiente.
 */
void Client::reset()
{
	closeFile();
	// Mismo truco que en clearRequest(): clear() no liberaria la memoria reservada.
	// No se hace en clearSendBuffer() porque se llama con cada bloque de un archivo.
	std::string().swap(_sendBuffer);
	resetBytesSent();
	clearRequest();
	_config = NULL;
	_sessionId.clear();
	_sessionCookie.clear();
}

/**
 * Check if the client is currently sending a file.
 * 
 * @return True if the client is sending a file, false otherwise.
 */
bool Client::isSendingFile() const
{
	return _fileFd != -1;
}

/**
 * Set the file descriptor and size for the file being sent to the client.
 * 
 * @param fileFd The file descriptor of the file.
 * @param fileSize The size of the file in bytes.
 */
void Client::setFile(int fileFd, size_t fileSize)
{
	_fileFd = fileFd;
	_fileBytesRemaining = fileSize;
}

/**
 * Close the file being sent to the client.
 */
void Client::closeFile()
{
	if (_fileFd != -1)
	{
		DEBUG_OUT << "Closing file descriptor: " << _fileFd << std::endl;
		close(_fileFd);
		_fileFd = -1;
	}
	_fileBytesRemaining = 0;
}
