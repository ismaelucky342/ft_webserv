/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   Server.cpp                                         :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/10/28 18:43:58 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/24 15:52:28 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include <unistd.h> // close()
#include <fcntl.h> // fcntl()
#include <iostream>
#include <fstream>		// std::ifstream
#include <sstream>		// std::ostringstream
#include <sys/socket.h> // socket(), bind(), listen(), accept(), send(), recv()
#include <netinet/in.h> // sockaddr_in, htons(), ntohs(), INADDR_ANY
#include <sys/stat.h> // stat() Para obtener info de un archivo (tipo, tamaño, permisos, etc.)
#include <dirent.h> // opendir(), readdir(), closedir() Para leer el contenido de un directorio.
#include <cstdio> // remove() Para borrar un archivo.

#include "server/Server.hpp"
#include "debug.hpp"
#include <arpa/inet.h> // inet_ntoa(), inet_ntop(), inet_pton(), inet_addr()
#include "http/HTTPException.hpp"
#include "http/Autoindex.hpp"
#include "server/constants.hpp"
#include "colors.hpp"
#include "stringUtils.hpp"
#include "pathUtils.hpp"
#include "signals.hpp"
#include "server/constants.hpp"

/**
 * Constructor for the Server class.
 * 
 * @param config The configuration object containing server settings.
 */
Server::Server(const std::vector<Config> &configs)
{
	for (size_t i = 0; i < configs.size(); ++i)
	{
		const Config &config = configs[i];
		const std::vector<Listen> &confListens = config.getListens();

		for (size_t j = 0; j < confListens.size(); ++j)
		{
			const Listen &listen = confListens[j];
			ServerSocket *serverSocket = findServerSocket(listen);
			if (serverSocket == NULL) // No existe ningún ServerSocket compatible, así que creamos uno nuevo.
			{
				_serverSockets.push_back(ServerSocket(listen));
				serverSocket = &_serverSockets.back();
				serverSocket->setDefaultConfig(config); // El primero es el default provisional.
			}
			else
			{
				// Si el nuevo listen es 0.0.0.0 y el existente
				// era una interfaz concreta, el wildcard tiene prioridad.
				if (listen.getInterface() == "0.0.0.0" &&
					serverSocket->getListen().getInterface() != "0.0.0.0")
				{
					serverSocket->setListen(listen); // Actualizamos el listen del ServerSocket existente al nuevo listen con la interfaz "0.0.0.0"
					serverSocket->setDefaultConfig(config); // el config por defecto ahora es el del listen con la interfaz "0.0.0.0"
				}
			}
			serverSocket->addConfig(config); // Añadimos la configuración al ServerSocket.

		}
	}
}

// /**
//  * Copy constructor for the Server class.
//  * 
//  * @param other The Server object to copy from.
//  */
// Server::Server(const Server &other)
// 	: _serverSockets(other._serverSockets), _pollFds(other._pollFds), _clients(other._clients),
// 	  _parser(other._parser)
// {
// 	DEBUG_OUT << BOLD_GREEN << "Server copy constructor called" << RESET << std::endl;
// }

// /**
//  * Assignment operator for the Server class.
//  * 
//  * @param other The Server object to assign from.
//  * @return A reference to the assigned Server object.
//  */
// Server &Server::operator=(const Server &other)
// {
// 	if (this != &other)
// 	{
// 		_serverSockets = other._serverSockets;
// 		_pollFds = other._pollFds;
// 		_clients = other._clients;
// 		_parser = other._parser;
// 	}
// 	DEBUG_OUT << BOLD_GREEN << "Server assignment operator called" << RESET << std::endl;
// 	return *this;
// }

/**
 * Destructor for the Server class.
 */
Server::~Server()
{
	DEBUG_OUT << BOLD_RED << "Server destructor called" << RESET << std::endl;
	for (std::map<int, CgiHandler *>::iterator it = _cgiHandlers.begin(); it != _cgiHandlers.end(); ++it)
		delete it->second; // El destructor de CgiHandler mata al hijo si sigue vivo y cierra sus fds.
	_cgiHandlers.clear();
	for (std::vector<CgiHandler *>::iterator it = _cgiReapers.begin(); it != _cgiReapers.end(); ++it)
		delete *it; // La destruccion completa la limpieza si no queda otra iteracion del loop.
	_cgiReapers.clear();
	for (std::map<int, Client>::iterator it = _clients.begin(); it != _clients.end(); ++it)
		close(it->first); // Cerramos el socket del cliente antes de eliminar el objeto Client.
	_clients.clear(); // Limpiamos el map de clientes. No es estrictamente necesario porque el map se destruye al salir del destructor, pero es una buena práctica para dejar claro que estamos liberando recursos.
}

/**
 * Starts the server and enters the main loop to handle incoming connections and requests.
 */
void Server::start()
{
	for (size_t i = 0; i < _serverSockets.size(); ++i)
		_serverSockets[i]
			.startServerSocket();

	initPoll();
	runLoop();
}

/**
 * Initializes the poll structure to monitor the all the server sockets for incoming connections.
 */
void Server::initPoll()
{
	for (size_t i = 0; i < _serverSockets.size(); ++i)
	{
		struct pollfd
			serverPoll; //Un pollfd es una estructura (ya existente en la libreria poll.h) que contiene un descriptor de archivo (fd), los eventos que queremos escuchar (events) y los eventos que han ocurrido (revents).
		serverPoll.fd =
			_serverSockets[i]
				.getserverSocketFd(); // Obtenemos el descriptor de archivo del socket del servidor que hemos creado en la clase ServerSocket. Este es el socket que escuchará nuevas conexiones entrantes.
		serverPoll.events =
			POLLIN; // En este caso, vamos a escuchar el socket del servidor para ver si hay nuevas conexiones entrantes (POLLIN). Solo se activara si hay una nueva conexion entrante, no si hay datos para leer de un cliente ya conectado.
		serverPoll.revents =
			0; // Revents se inicializa a 0 porque aún no han ocurrido eventos. El kernel marcará el revents con el evento que haya ocurrido (si es que ocurre alguno) cuando llamemos a poll().

		_pollFds.push_back(
			serverPoll); // Agregamos el pollfd del servidor al vector de pollfd que vamos a pasar a la función poll(). De esta manera, el servidor estará escuchando nuevas conexiones entrantes en su socket.
		// El vector _pollFds contendrá todos los pollfd que queremos escuchar: el del servidor y los de los clientes conectados. Cuando llamemos a poll(), el kernel nos dirá cuáles de estos pollfd tienen eventos pendientes (nuevas conexiones o datos para leer).
		// Es como una lista de elementos a los que el poll estará atento y nos avisará cuando haya algo que atender.
	}
}

/**
 * Main loop of the server that waits for events on the monitored file descriptors and handles them accordingly.
 */
void Server::runLoop()
{
	while (g_running) // Flag global (volatile sig_atomic_t) que pone a 0 el handler de SIGINT.
	{
		DEBUG_OUT << "---- BEFORE POLL ----" << std::endl;
		if (::debug::enabled())
			printPollFds();
		size_t fdsSize = _pollFds.size(); // Guardo el tamaño del vector de pollfd antes de entrar en el bucle, porque si aceptamos un nuevo cliente, el tamaño del vector aumentará y así evitamos recorrer los nuevos elementos añadidos en esta vuelta del bucle, que no tienen eventos pendientes y que podrían causar problemas.
		int pollCount = poll(_pollFds.data(), fdsSize, POLL_TIMEOUT); //Activamos el Poll para que empiece a escuchar los eventos. Parametros: array de pollfd, número de fds, timeout (-1 = infinito, 1000 = 1 segundo). Lo ponemos a 1 segundo para que el poll no se quede bloqueado indefinidamente y podamos salir del bucle si g_running se pone a 0 (SIGINT), además de para poder revisar timeouts de clientes.
		DEBUG_OUT << "poll() returned " << pollCount << std::endl;
		if (::debug::enabled())
			printPollFds();

		if (pollCount == -1)
		{
			if (!g_running)
				break; // Si g_running es 0, significa que hemos recibido un SIGINT y debemos salir del bucle.
			std::cerr << "Error in poll()" << std::endl;
			continue;
		}
		for (size_t i = 0; i < fdsSize; ++i) //Cuando ocurre un evento en cualquiera de los elementos en los que esta escuchando el poll, se sale y tenemos que recorrerlos con el bucle pasando por todos (incluso los que no tienen eventos activos en su revent.)
		{
			struct pollfd pfd = _pollFds[i]; // Hacemos copia local para evitar problemas de invalidacion de referencias (cuando un vector crece, puede mover toda la info a un nuevo bloque y esto invalida los punteros y referencias.) Estp puede ocurrir al aceptar nuevos clientes y añadirlos al vector. La copia local hace que como no tenemos que modificar nada de esa copia, nos evite el rpblema de la referencia.
			if (pfd.fd == -1 || pfd.revents == 0) // Si el fd es -1, significa que es un elemento inválido (ya no lo estamos escuchando). Si revents es 0, significa que no hay eventos pendientes en este fd. En ambos casos, pasamos al siguiente elemento.
				continue;
			ServerSocket *serverSocket = getServerSocketByFd(pfd.fd);
			// 1. Fds de un CGI en curso (stdin/stdout del proceso hijo).
			int cgiClientFd = -1;
			bool cgiStdin = false;
			CgiHandler *cgi = getCgiByFd(pfd.fd, cgiClientFd, cgiStdin);
			if (cgi != NULL)
			{
				handleCgiEvent(pfd.fd, pfd.revents, cgiClientFd, cgiStdin);
				continue;
			}
			// 2. POLLNVAL: el fd ya no existe, no hay que hacer close().
			if (pfd.revents & POLLNVAL)
			{
				if (serverSocket != NULL) // Si el error ocurre en un socket de escucha.
					throw std::runtime_error("Listening socket is POLLNVAL");
				std::cerr << "POLLNVAL on fd " << pfd.fd << std::endl; // Indica un bug nuestro, como por ejemplo, un socket que se ha cerrado pero aún está en el vector de poll.
				disconnectClient(i, false);
				continue;
			}
			// 3. Sockets de escucha.
			if (serverSocket != NULL) //Si el elemento es uno de los sockets de servidor ( tambien llamado socket de escucha), entonces es una nueva conexion entrante y tenemos que aceptarla. Si no es un socket de servidor, entonces es un socket de cliente y tenemos que leer o escribir en el.
			{
				if (pfd.revents & POLLIN) // Si el elemento es el propio servidor y tiene un evento pendiente (revents != 0) y ese evento es POLLIN (una nueva conexión entrante). EL & es un and bit a bit, porque el revent se maneja por bits para cada tipo de evento. Si el revent tiene el bit de POLLIN activado, significa que hay datos para leer o una nueva conexión entrante. Por eso se hace en & con el bit del POLLIN que nos asegura que, al menos el bit del POLLIN esta activo.
					acceptClient(*serverSocket);
				else if (pfd.revents & (POLLERR | POLLHUP)) // Si el error ocurre en un socket de servidor, significa que hay un problema con el socket de escucha del servidor. Esto es crítico porque el servidor no podrá aceptar nuevas conexiones. En este caso, lanzamos una runtime_error para indicar que hay un error en el socket, esta llegaria al main y saldriamos del programa.
					throw std::runtime_error("Error on listening socket");
				continue;
			}
			// 4. Error en cliente: no hay nada que rescatar.
			if (pfd.revents & POLLERR)
			{
				disconnectClient(i, true);
				continue;
			}

			// 5. Lectura. Se hace antes de mirar POLLHUP por si quedan datos pendientes.
			if (pfd.revents & POLLIN) //  El socket del cliente tiene datos disponibles para ser leídos mediante recv().
			{
				if (!readFromClient(pfd.fd))
				{
					disconnectClient(i, true);
					continue;
				}
			}
			// 6. POLLHUP en un socket de cliente: ya no podemos responderle.
			if (pfd.revents & POLLHUP)
			{
				disconnectClient(i, true);
				continue;
			}
			// 7. Escritura (solo llega si el cliente sigue vivo).
			if (pfd.revents & POLLOUT)
			{
				if (!writeToClient(pfd.fd))
					disconnectClient(i, true);
			}
		}
		checkClientTimeouts(); // desconecta clientes inactivos (usa removeClient).
		checkCgiTimeouts(); // mata los CGI que superen el timeout y responde 504 al cliente.
		checkCgiProcesses(); // Recoge sin bloquear los procesos CGI que ya no están asociados a un cliente.
		cleanupDisconnectedClients(); // Limpiamos los clientes desconectados del vector de pollfd (marcados con -1) para no seguir escuchando en ellos. No se eliminan en el momento del problema para no tener problemas de indices en el recorrido del vector de pollfd. Se hace al final de la vuelta del bucle para que no afecte a la iteración actual.
	}
}

/**
 * Sets the event for a client socket in the poll structure.
 * 
 * clientSocket: The socket connected to the client.
 * events: The events to monitor.
 */
void Server::setPollEvent(int clientSocket, short events)
{
	for (size_t i = 0; i < _pollFds.size(); ++i)
	{
		if (_pollFds[i].fd == clientSocket)
		{
			_pollFds[i].events = events;
			return;
		}
	}
}

/**
 * Prints the poll file descriptors and their events for debugging purposes.
 */
void Server::printPollFds() const
{
	DEBUG_OUT << "Poll FDs:" << std::endl;

	for (size_t i = 0; i < _pollFds.size(); ++i)
	{
		DEBUG_OUT << "  fd=" << _pollFds[i].fd
				  << " events=" << _pollFds[i].events
				  << " revents=" << _pollFds[i].revents
				  << std::endl;
	}
}

/**
 * Accepts a new client connection and adds it to the poll structure for monitoring.
 */
void Server::acceptClient(ServerSocket &serverSocket)
{
	struct sockaddr_in clientAddr;
	socklen_t clientAddrLen = sizeof(clientAddr);

	int clientSocket =
		accept(serverSocket.getserverSocketFd(), (struct sockaddr *)&clientAddr, &clientAddrLen);
	if (clientSocket == -1)
	{
		std::cerr << "Error accepting client connection" << std::endl;
		return;
	}

	// Evitamos que el socket del cliente se herede tras un execve().
	if (fcntl(clientSocket, F_SETFD, FD_CLOEXEC) == -1)
	{
		std::cerr << "Error setting FD_CLOEXEC on client socket" << std::endl;
		close(clientSocket);
		return;
	}

	int flags = fcntl(clientSocket, F_GETFL, 0); // Obtenemos los flags actuales del socket para poder modificarlos y poner el socket en modo no bloqueante.
	if (flags == -1)
	{
		std::cerr << "Error getting client socket flags" << std::endl;
		close(clientSocket);
		return;
	}

	if (fcntl(clientSocket, F_SETFL, flags | O_NONBLOCK) == -1) // Ponemos el socket del cliente en modo no bloqueante para que las operaciones de lectura y escritura no bloqueen el flujo del programa. Esto es importante para poder manejar múltiples clientes simultáneamente sin que uno de ellos bloquee a los demás.
	{
		std::cerr << "Error setting client socket non-blocking" << std::endl;
		close(clientSocket);
		return;
	}

	// Creamos el objeto Client para el cliente que acabamos de aceptar.
	Client client(clientSocket, serverSocket);

	try
	{
		// Insertamos una copia del objeto en el mapa.
		std::pair<std::map<int, Client>::iterator, bool> result = _clients.insert(std::make_pair(clientSocket, client));
		if (!result.second)
		{
			close(clientSocket);
			return;
		}

		// Creamos el pollfd correspondiente al cliente.
		struct pollfd clientPoll;
		clientPoll.fd = clientSocket;
		clientPoll.events = POLLIN;
		clientPoll.revents = 0;

		_pollFds.push_back(clientPoll); // lo añadimos en el vector de elementos a escuchar.
		DEBUG_OUT << "New client connected: " << inet_ntoa(clientAddr.sin_addr) << ":" << ntohs(clientAddr.sin_port) << std::endl; // inet_ntoa convierte la dirección IP del cliente de formato binario a formato de cadena legible. ntohs convierte el puerto del cliente de orden de bytes de red a orden de bytes del host para que se pueda mostrar correctamente.
	}
	catch (...)
	{
		_clients.erase(clientSocket);
		close(clientSocket);
		throw;
	}
}

/**
 * Reads data from a client socket and processes the request if complete.
 * 
 * @param clientSocket The socket connected to the client.
 * @return false if the client has to be disconnected due to a client side disconnection or an error occurred, true otherwise.
 */
bool Server::readFromClient(int clientSocket)
{
	char buffer[4096];
	Client &client = getClient(clientSocket);

	ssize_t bytes = recv(clientSocket, buffer, sizeof(buffer), 0); //Leemos lo que nos envia el cliente
	// bytes > 0: data received, bytes == 0: client disconnected in a good way, bytes < 0: error o eagain (no hay datos disponibles en este momento, pero el cliente sigue conectado).
	DEBUG_OUT << "recv() returned: " << bytes << std::endl;
	if (bytes == 0)
	{
		DEBUG_OUT << "Client disconnected in good way." << std::endl;
		return false;
	}
	else if (bytes < 0) // Podria darse que sea un EAGAIN o EWOULDBLOCK, lo cual significa que no hay datos disponibles en este momento, pero el cliente sigue conectado. Como no podemos usar errno para chequear que es un EAGAIN o EWOULDBLOCK, daremos por hecho que un pollin activado significa que hay datos disponibles para leer, y si recv() devuelve -1, entonces es un error real y desconectamos al cliente. Lo mismo para pollout, si el pollout se activa y el send() devuelve -1, entonces es un error real y desconectamos al cliente. Lo normal seria comprobar si es un EAGAIN o EWOULDBLOCK con errno y si lo es , simplemente salir de la funcion y esperar a que el poll vuelva a activarse, ya que querria decir que por algun motivo los datos que estaban pendientes de leerse  ya no lo estan y por favor espera a la siguiente vuelta para ver si vuelven a estar.
	{
		std::cerr << "Error receiving data from client." << std::endl;
		return false;
	}
	client.setLastActivity(time(NULL)); // Actualizamos el tiempo de la última actividad del cliente para poder manejar timeouts de clientes inactivos.
	DEBUG_OUT << "Request received: "; DEBUG_OUT.write(buffer, bytes); DEBUG_OUT << std::endl; //Linea para mostrar por pantalla la peticion y poder entenderla. IMP: luego podemos quitarla.
	client.getRecvBuffer().append(buffer, bytes); //Añadimos lo que hemos leido al buffer de recepcion del cliente. Esto es importante porque el cliente puede enviar la peticion en varios paquetes y tenemos que ir acumulando todo hasta tener la peticion completa.

	// Si este cliente tiene un CGI en curso no procesamos otra peticion hasta que
	// el CGI termine y su respuesta se haya enviado. En la practica no llegamos
	// aqui: tryStartCgi() deja de escuchar POLLIN en el socket mientras dura el CGI.
	if (_cgiHandlers.find(clientSocket) == _cgiHandlers.end())
		processNextRequest(clientSocket);
	return true;
}

/**
 * @brief Writes data to the client socket.
 * @param clientSocket The socket of the client.
 * @return false if the client has to be disconnected due to an error or a not keep-alive connection, true otherwise.
 */
bool Server::writeToClient(int clientSocket)
{
	Client &client = getClient(clientSocket);
	std::string &sendBuffer = client.getSendBuffer();

	// 1. Enviar los datos pendientes del buffer.
	if (client.getBytesSent() < sendBuffer.size())
	{
		ssize_t bytesSent = send(
			clientSocket,
			sendBuffer.c_str() + client.getBytesSent(),
			sendBuffer.size() - client.getBytesSent(),
			0);
		if (bytesSent <= 0) // Si los bytes enviados son 0 es un error porque el pollout nos indica que el socket estaba listo para recibir datos porque tenia espacio pero cuando el send no envia nada (0) entonces se supone que es un error. En el -1 no podemos comprobar si es errno = EAGAIN por lo que entendemos que es un error al haber sido avisados de POLLOUT.
		{
			std::cerr << "Error sending data to client." << std::endl;
			return false;
		}
		client.setLastActivity(time(NULL)); // Actualizamos el tiempo de la última actividad del cliente para poder manejar timeouts de clientes inactivos.
		client.addBytesSent(bytesSent);
		DEBUG_OUT << "Sent " << bytesSent << " total to " << sendBuffer.size() << " bytes to client." << std::endl;
		//Si la respuesta no se ha enviado completamente, salimos y esperamos a que el socket del cliente esté listo para enviar más datos.
		if (client.getBytesSent() < sendBuffer.size())
		{
			DEBUG_OUT << "Response not fully sended yet." << std::endl;
			return true;
		}
	}

	//2. El buffer se ha enviado complemtamente, reseteamos el buffer de envio y los bytes enviados para poder procesar la siguiente petición.
	client.clearSendBuffer();
	client.resetBytesSent();

	// 3. Si estamos enviando un archivo, cargamos el siguiente bloque.
	if (client.isSendingFile())
	{
		DEBUG_OUT << "---------La respuesta va a leer de un archivo..." << std::endl;
		if (client.getFileBytesRemaining() > 0)
		{
			char fileBuffer[FILE_BUFFER_SIZE];

			size_t bytesToRead = client.getFileBytesRemaining();
			if (bytesToRead > FILE_BUFFER_SIZE)
				bytesToRead = FILE_BUFFER_SIZE;

			ssize_t bytesRead = read(
				client.getFileFd(),
				fileBuffer,
				bytesToRead);

			if (bytesRead <= 0)
			{
				std::cerr << "Error reading file." << std::endl;
				return false;
			}

			client.getSendBuffer().assign(fileBuffer, static_cast<size_t>(bytesRead)); // Asignamos el bloque de bytes leídos del archivo al buffer de envío del cliente. Usamos assign porque estamos enviando bytes leídos del archivo, que puede ser una imagen asi que no podemos asignar con el '=' porque eso se basaría en el '\0' para saber donde termina la cadena y en este caso no podemos asumir que el archivo tenga un '\0' al final. Por eso usamos assign que nos permite especificar el tamaño exacto de los bytes a asignar.
			client.subtractFileBytesRemaining(static_cast<size_t>(bytesRead));
			DEBUG_OUT << "---------Read " << bytesRead << " bytes from file, " << client.getFileBytesRemaining() << " bytes remaining." << std::endl;
			return true;
		}

		// Ya hemos enviado todos los bytes del archivo, cerramos el archivo.
		DEBUG_OUT << "---------File fully sended, closing file." << std::endl;
		client.closeFile();
	}
	
	//4. Si la respuesta se ha enviado completamente.
	if (client.isKeepAlive()) // Si se mantiene vivo... Si no hay otra petición completa, cambiamos el evento a POLLIN para esperar a que llegue la siguiente petición.
	{
		client.reset(); //Reseteamos los campos de cliente necesarios para poder procesar peticiones.
		if (!processNextRequest(clientSocket)) // Comprobamos si hay otra petición completa en el buffer de recepción del cliente y la procesamos inmediatamente.
			setPollEvent(clientSocket, POLLIN); // Si no hay otra petición completa, salimos al bucle de enventos pero esta vez primero camos en POLLIN para esperar a que llegue la siguiente petición.
		return true; // Si hemos procesado nueva petición, salimos para volver a entrar en el bucle de eventos (el poll loop) y no acaparar el hilo de ejecución. Seguira como POLLOUT si se proceso bien la peticion y POLLIN si no habia otra peticion completa y se ha puesto a esperar a que llegue la siguiente.
	}
	else //Si no tiene que mantenerse vivo porque isKeepAlive() devuelve false, cerramos la conexión con el cliente.
		return false;
}

/**
 * Gets a client from map of clients in the server.
 * 
 * @param clientSocket The socket connected to the client.
 * @return A reference to the client object.
 */
Client &Server::getClient(int clientSocket)
{
	std::map<int, Client>::iterator it = _clients.find(clientSocket);
	if (it == _clients.end())
		throw std::runtime_error("Client not found");
	return it->second;
}

/**
 * Disconnects a client from the server by its index in the poll structure, closing the socket and removing it from the poll structure.
 * 
 * @param index The index of the client in the poll structure.
 * @param doClose Whether to close the socket.
 */
void Server::disconnectClient(size_t index, bool doClose)
{
	int fd = _pollFds[index].fd;
	if (fd == -1)
		return; // Ya eliminado
	if (doClose)
		close(fd);
	_pollFds[index].fd = -1;

	cleanupCgi(fd); // Si este cliente tenia un CGI en curso, lo matamos y limpiamos sus fds del poll.

	std::map<int, Client>::iterator it = _clients.find(fd);
	if (it != _clients.end())
		it->second.closeFile();

	_clients.erase(fd);
	DEBUG_OUT << "Client disconnected." << std::endl;
}

/**
 * Disconnects a client from the server by its file descriptor, closing the socket and removing it from the poll structure.
 * 
 * @param clientSocketFd The file descriptor of the client socket.
 * @param doClose Whether to close the socket.
 */
void Server::disconnectClientByFd(int clientSocketFd, bool doClose)
{
	for (size_t i = 0; i < _pollFds.size(); ++i)
	{
		if (_pollFds[i].fd == clientSocketFd)
		{
			disconnectClient(i, doClose);
			return;
		}
	}
}

/**
 * Cleans up the poll file descriptors by removing those that are marked as disconnected (-1).
 */
void Server::cleanupDisconnectedClients()
{
	for (int i = static_cast<int>(_pollFds.size()) - 1; i >= 0; --i) // Recorremos el vector de pollfd desde el final hacia el principio para evitar problemas de indices al borrar elementos. Uso int en lugar de size_t para poder hacer i-- sin problemas de underflow cuando lleguemos al ultimo valor para salir del buble, por lo que hay que hacer static_cast porque el valor era un size_t.
	{
		if (_pollFds[i].fd == -1)
			_pollFds.erase(_pollFds.begin() + i);
	}
}

/**
 * Sets the connection type (keep-alive or close) for a client based on the HTTP request headers.
 * If the request is HTTP/1.1, the connection is persistent by default unless "Connection: close" is specified.
 * If the request is HTTP/1.0, the connection is not persistent by default unless "Connection: keep-alive" is specified and "Connection: close" is not specified.
 * 
 * @param client The client object.
 * @param request The HTTP request object.
 */
void Server::updateClientKeepAlive(Client &client)
{
	std::string connection = client.getRequest().getHeader("Connection");
	std::string version = client.getRequest().getVersion();

	bool closeToken = hasConnectionToken(connection, "close");
	bool keepAliveToken = hasConnectionToken(connection, "keep-alive");

	if (version == "HTTP/1.1")
		client.setKeepAlive(!closeToken); // En HTTP/1.1, la conexión es persistente por defecto, a menos que se indique "Connection: close". 
	else if (version == "HTTP/1.0")
		client.setKeepAlive(keepAliveToken && !closeToken); // En HTTP/1.0, la conexión no es persistente por defecto, a menos que se indique "Connection: keep-alive" y no se indique "Connection: close", ya que "close" tiene prioridad sobre "keep-alive" si ambos están presentes.
	else
		throw HTTPException(HTTP_VERSION_NOT_SUPPORTED, true); // Si la versión del protocolo no es ni HTTP/1.0 ni HTTP/1.1, lanzamos una excepción indicando que la versión no es soportada.
}

/**
 * Checks the timeouts of all connected clients.
 * If a client has been inactive for longer than the specified timeout, it is disconnected.
 */
void Server::checkClientTimeouts()
{
	time_t curretTime = time(NULL);
	std::map<int, Client>::iterator it = _clients.begin();
	while (it != _clients.end())
	{
		if (_cgiHandlers.find(it->first) != _cgiHandlers.end()) // Con un CGI en curso manda el timeout del CGI (checkCgiTimeouts), no el del cliente. Es decir, si el cliente tiene un CGI en curso, no lo desconectamos por timeout de cliente, sino que lo desconectamos por timeout de CGI.
		{
			++it;
			continue;
		}
		if (difftime(curretTime, it->second.getLastActivity()) >= CLIENT_TIMEOUT)
		{
			DEBUG_OUT << "Client timed out." << std::endl;
			int fd = it->first; // Guardamos el fd del cliente antes de desconectarlo, porque al desconectarlo se borrará del mapa y el iterador it se invalidará.
			++it; // Incrementamos el iterador antes de desconectar al cliente para evitar invalidar el iterador al borrar el cliente del mapa.
			disconnectClientByFd(fd, true); 
		}
		else
			++it;
	}
}

/**
 * Processes the next HTTP request from a client's receive buffer.
 * 
 * @param clientSocket The socket connected to the client.
 * @return True if a complete request was processed, false otherwise.
 */
bool Server::processNextRequest(int clientSocket)
{
	Client &client = getClient(clientSocket);
	HTTPRequestParser parser;
	int fileFd = -1;
	size_t fileSize = 0;
	const Config *config = NULL; // Puntero que nos señalará al config a usar para esa peticion con comprobación de validez de uso para el host y la interfaz/puerto del socket del cliente. Comprobamos que el config sea utilizable por el cliente de la petición para no dar acceso a directorios Prohibidos.

	size_t headersEnd = parser.getHeadersEnd(client.getRecvBuffer());
	if (headersEnd == std::string::npos) //Si no hemos encontrado el final de una peticion, salimos y esperamos a que llegue el resto de la peticion. Esto es importante porque el cliente puede enviar la peticion en varios paquetes y tenemos que ir acumulando todo hasta tener la peticion completa.
	{
		DEBUG_OUT << "Request Headers not complete yet." << std::endl;
		return false;
	}
	try
	{
		std::string rawHeaders = client.getRecvBuffer().substr(0, headersEnd); //Obtenemos la subcadena de los headers de a peticion, ya que hemos comprobado que hemos recibido todos los headers.
		parser.parseRequestLine(client.getRequest(), rawHeaders); //Parseamos la request line de la peticion y la guardamos en el objeto HTTPRequest del cliente. (el método, la ruta y la versión del protocolo).
		parser.parseHeaders(client.getRequest(), rawHeaders); //Parseamos los headers de la peticion y los guardamos en el objeto HTTPRequest del cliente. (los headers son un map de key-value).
		if (client.getRequest().getVersion() == "HTTP/1.1" && !client.getRequest().hasHeader("Host")) // Si la version del protocolo es HTTP/1.1 y no hay header Host, lanzamos una excepción indicando que la petición es incorrecta. Esto es importante porque en HTTP/1.1 el header Host es obligatorio.
			throw HTTPException(BAD_REQUEST, true);
		if (client.getRequest().getVersion() == "HTTP/1.0" && client.getRequest().hasHeader("Transfer-Encoding")) // Si la version del protocolo es HTTP/1.0 y hay header Transfer-Encoding, lanzamos una excepción indicando que la petición es incorrecta. Esto es importante porque en HTTP/1.0 el header Transfer-Encoding no es soportado.
			throw HTTPException(BAD_REQUEST, true);
		config = getConfigFromHost(client.getRequest().getHeader("Host"), client.getServerSocket(), clientSocket); // CLAVE: Obtenemos el config a utilizar para esta petición, comprobando que sea válido para el host y la interfaz/puerto del socket del cliente. Comprobamos que el config sea utilizable por el cliente de la petición para no dar acceso a directorios Prohibidos.
		if (config == NULL)
			throw HTTPException(FORBIDDEN, true); // Si no hay un config valido para el host, devolvemos un error 403 Forbidden. Esto es importante porque si no hay un config valido, significa que el host no esta permitido y no podemos servir la peticion.
		
		size_t requestEnd = std::string::npos;
		std::string  body;
		if (client.getRequest().hasHeader("Transfer-Encoding"))  //La peticion viene dividida en chunks.
		{
			DEBUG_OUT << YELLOW << "Request has Transfer-Encoding: chunked" << RESET << std::endl;
			if (!processChunkedBody(client, config, headersEnd, requestEnd, body)) //Procesamos el body de la peticion con Transfer-Encoding: chunked. Si no se ha recibido todo el body, salimos y esperamos a que llegue el resto de la peticion.
				return false;
		}
		else if (client.getRequest().hasHeader("Content-Length"))
		{
			DEBUG_OUT << YELLOW << "Request has Content-Length" << RESET << std::endl;
			if (!processContentLengthBody(client, config, headersEnd, requestEnd, body)) //Procesamos el body de la peticion con Content-Length. Si no se ha recibido todo el body, salimos y esperamos a que llegue el resto de la peticion.
				return false;
		}
		else
		{
			requestEnd = headersEnd;
			body = "";
		}
		parser.parseNormalizedBody(client.getRequest(), body); //Guardamos el body de la peticion ya normalizado en el objeto HTTPRequest del cliente.
		if (::debug::enabled())
			DEBUG_OUT << "Request complete: " << std::endl << client.getRecvBuffer().substr(0, requestEnd) << std::endl;
		client.getRecvBuffer().erase(0, requestEnd); //Eliminamos la primera peticion completa del buffer de recepcion del cliente. Esto es importante porque el cliente puede enviar varias peticiones en un solo paquete y tenemos que ir procesando una a una.
		DEBUG_OUT << "Resto del recvBuffer: " << std::endl << client.getRecvBuffer() << std::endl;
		client.getRequest().print();
		updateClientKeepAlive(client); // Establecemos si la conexión es persistente o no según los headers de la petición y la versión del protocolo.

		if (tryStartCgi(client, config)) // Si la petición va dirigida a un CGI, arrancamos el proceso y dejamos la respuesta pendiente hasta que termine (se gestiona en el poll).
			return true;

		HTTPResponse response = handleRequest(client.getRequest(), config, fileFd, fileSize); //Manejamos la peticion y generamos la respuesta correspondiente. Esto implica leer el fichero solicitado, generar la cabecera de la respuesta y el cuerpo de la respuesta o el fd del fichero a leer.
		prepareResponseForSending(client, response, fileFd, fileSize); //Preparamos la respuesta para ser enviada al cliente. Esto implica serializar la cabecera de la respuesta y el cuerpo de la respuesta o el fd del fichero a leer.
		DEBUG_OUT << "---------Response serialized:" << std::endl << client.getSendBuffer() << std::endl; //IMP DEBUGGER Linea para mostrar por pantalla la respuesta y poder entenderla. IMP: luego podemos quitarla.
		setPollEvent(clientSocket, POLLOUT); // Cambiamos el evento a POLLOUT para que el poll nos avise cuando el socket del cliente esté listo para que le enviemos datos.
		return true;
	}
	catch (const HTTPException &e)
	{
		if (fileFd != -1)
		{
			close(fileFd);
			fileFd = -1;
		}
		HTTPResponse response = createErrorResponse(e, config, fileFd, fileSize); // Si ocurre una excepción HTTP (por ejemplo, un error de parseo de la solicitud), generamos una respuesta de error correspondiente y la enviamos al cliente.
		prepareResponseForSending(client, response, fileFd, fileSize); //Preparamos la respuesta para ser enviada al cliente. Esto implica serializar la cabecera de la respuesta y el cuerpo de la respuesta o el fd del fichero a leer.
		DEBUG_OUT << "---------Response serialized in HTTP error management:  " << std::endl << client.getSendBuffer() << std::endl; //IMP DEBUGGER Linea para mostrar por pantalla la respuesta y poder entenderla. IMP: luego podemos quitarla.
		if (e.getCloseConnection()) // Si la petición no se ha consumido completamente, cerramos la conexión para evitar interpretar los datos pendientes como una nueva petición.
			client.setKeepAlive(false);
		setPollEvent(clientSocket, POLLOUT);
		return true;
	}
}

/**
 * @brief Process a chunked request body.
 * @param client The client for which to process the request body.
 * @param config The configuration to use for the request.
 * @param headersEnd The position in the receive buffer (recvBuffer) where the headers end.
 * @param requestEnd The position in the receive buffer (recvBuffer) where the entire request (headers + body) ends. It will be updated by this function.
 * @param body The body of the request. It will be updated by this function.
 * @return True if the body was processed successfully, false if the request is incomplete or invalid. It throws an HTTPException if the request is invalid.
 * @throws HTTPException if the request is malformed.
 */
bool Server::processChunkedBody(Client &client, const Config *config, const size_t &headersEnd, size_t &requestEnd, std::string &body)
{
	HTTPRequestParser parser;
	if (client.getRequest().hasHeader("Content-Length")) //No se aceptan transfer-encoding y content-length a la vez, porque es una contradicción. Si el cliente envia ambos headers, devolvemos un error 400 Bad Request.
		throw HTTPException(BAD_REQUEST, true);
	std::string transferEncoding = stringUtils::toLowerString(client.getRequest().getHeader("Transfer-Encoding")); //Obtenemos el valor del header Transfer-Encoding y lo pasamos a minúsculas para poder compararlo con "chunked". Porque HTTP en la codificacion no diferencia entre mayusculas y minusculas en el tipo de la codificación de transferencia. Chunked sería tan válido como CHUNKED o Chunked.
	if (transferEncoding != "chunked")
		throw HTTPException(NOT_IMPLEMENTED, true);
	if (!parser.parseChunkedBody(client.getRecvBuffer(), headersEnd, config->getClientMaxBodySize(), requestEnd, body)) //Parseamos el body de la peticion con Transfer-Encoding: chunked. Si no se ha recibido todo el body, salimos y esperamos a que llegue el resto de la peticion. Si esta completa y se ha procesado bien, nos dará configurado correctamente requestEnd y body.
		return false;
	return true;
}

/**
 * Processes the body of an HTTP request with a Content-Length header.
 *
 * @param client The client for which to process the request body.
 * @param config The configuration to use for the request.
 * @param headersEnd The position in the receive buffer (recvBuffer) where the headers end.
 * @param requestEnd The position in the receive buffer (recvBuffer) where the entire request (headers + body) ends.
 * @param body The body of the request. Where the content processed will be stored and returned.
 * @return True if the body was processed successfully, false if the request is incomplete or invalid.
 */
bool Server::processContentLengthBody(Client &client, const Config *config, const size_t &headersEnd, size_t &requestEnd, std::string &body)
{
	HTTPRequestParser parser;
	size_t contentLength = 0;
	std::string value = client.getRequest().getHeader("Content-Length");

	if (!stringUtils::parseSizeT(value, contentLength)) //Parseamos el Content-Length de la peticion y lo guardamos en contentLength.
		throw HTTPException(BAD_REQUEST, true); // Si no se puede parsear el Content-Length porque tiene un formato incorrecto para un size_t, devolvemos un error 400 Bad Request.
	if (config->getClientMaxBodySize() != 0 && contentLength > config->getClientMaxBodySize()) //Si el Content-Length de la peticion es mayor que el client_max_body_size del config, lanzamos una excepción indicando que la petición es demasiado grande. En caso de que la configuracion  tenga client_max_body_size = 0, significa que no hay limite de tamaño de body, por lo que no lanzamos la excepción. (Asi funciona Nginx).
		throw HTTPException(CONTENT_TOO_LARGE, true);
	if (!parser.parseContentLengthBody(client.getRecvBuffer(), headersEnd, contentLength, requestEnd, body)) //Parseamos el body de la peticion con Content-Length. Si no se ha recibido todo el body, salimos y esperamos a que llegue el resto de la peticion. Si esta completa y se ha procesado bien, nos dará configurado correctamente requestEnd y body.
		return false;
	return true;
}

/**
 * Validates a configuration for a specific client checking the local address and port of the request.
 * 
 * @param config The configuration to validate.
 * @param clientSocket The socket connected to the client.
 * @return A pointer to the valid configuration object, or NULL if invalid.
 */
const Config *Server::isValidConfig(const Config *config, int clientSocket)
{
	struct sockaddr_in localAddr;
	socklen_t addrLen = sizeof(localAddr);
	if (getsockname(clientSocket, (struct sockaddr *)&localAddr, &addrLen)< 0)
		throw HTTPException(INTERNAL_SERVER_ERROR, true);
	std::string localInterface = inet_ntoa(localAddr.sin_addr);
	int localPort = ntohs(localAddr.sin_port);
	DEBUG_OUT << "---------------------------------------------Local interface: " << localInterface << ", Local port: " << localPort << std::endl;

	const std::vector<Listen>& listens = config->getListens();
	for (size_t i = 0; i < listens.size(); ++i)
	{
		const Listen &listen = listens[i];
		if (listen.getPort() != localPort)
			continue;
		if (listen.getInterface() == "0.0.0.0" || sameInterface(listen.getInterface(), localInterface)) // Si la interfaz es la global (0.0.0.0) o si es la misma (localhost y 127.0.0.1 se consideran iguales), entonces el config es válido para este cliente.	
			return config;
	}
	return NULL;
}

/**
 * Gets the configuration for a specific host from the server socket.
 * 
 * @param host The host name to look for.
 * @param serverSocket The server socket to search in.
 * @return A pointer to the configuration object, or NULL if not found.
 */
const Config *Server::getConfigFromHost(const std::string &host, const ServerSocket &serverSocket, int clientSocket)// IMP Revisar hecho rapido AQUIIIIII
{
	const Config *config = NULL;
	std::string interface;
	if (!host.empty())
	{	
		size_t colonPos = host.find(':');
		if (colonPos == std::string::npos)
			interface = host;
		else
			interface = host.substr(0, colonPos);
		config = serverSocket.getConfigFromKey(interface);
	}
	if (config == NULL)
		config = serverSocket.getDefaultConfig();
	return isValidConfig(config, clientSocket);
}


/**
 * Combina los valores del servidor y las directivas de la ruta seleccionada.
 * @param config Configuración del servidor virtual.
 * @param location Ruta seleccionada o NULL si no hay una coincidencia.
 * @return Configuración aplicable a la petición, incluido el destino de subida si existe.
 */
EffectiveConfig Server::resolveConfig(const Config *config, const Location *location) const
{
	EffectiveConfig effective;

	effective.root = config->getRoot();
	effective.index = config->getIndex();
	effective.autoindex = config->getAutoindex();
	effective.hasRedirect = config->hasRedirect();
	if (config->hasRedirect())
	{
		effective.redirectCode = config->getRedirectCode();
		effective.redirectTarget = config->getRedirectTarget();
	}	
	effective.hasCgi = false;
	if (location != NULL)
	{
		if (location->hasRoot())
			effective.root = location->getRoot();
		if (location->hasIndex())
			effective.index = location->getIndex();
		if (location->hasAutoindex())
			effective.autoindex = location->getAutoindex();
		if (location->hasRedirect())
		{
			effective.hasRedirect = true;
			effective.redirectCode = location->getRedirectCode();
			effective.redirectTarget = location->getRedirectTarget();
		}
		if (location->hasUploadStore())
		{
			effective.uploadStore = location->getUploadStore();
			effective.uploadLocationPath = location->getPath();
		}
		if (location->hasCgi())
		{
			effective.hasCgi = true;
			effective.cgiExtension = location->getCgiExtension();
			effective.cgiExecutable = location->getCgiExecutable();
		}
	}
	return effective;
}

/**
 * Aplica las redirecciones y los métodos permitidos antes de despachar una petición sin CGI.
 * @param request Petición HTTP con el cuerpo completo.
 * @param config Configuración del servidor virtual.
 * @param fileFd Salida con el descriptor del archivo a enviar, o -1.
 * @param fileSize Salida con el tamaño del archivo a enviar, o 0.
 * @return Respuesta HTTP que se enviará al cliente.
 */
HTTPResponse Server::handleRequest(const HTTPRequest &request, const Config *config, int &fileFd, size_t &fileSize)
{
	fileFd = -1;
	fileSize = 0;
	const Location *location = config->findLocation(request.getPath());
	EffectiveConfig effectiveConfig = resolveConfig(config, location);
	if (location == NULL)
		DEBUG_OUT << RED << "Location not found for path: " << request.getPath() << RESET << std::endl;
	if (location != NULL)
	{
		DEBUG_OUT << MAGENTA << "Location found: " << RESET<< std::endl;
		location->print();
	}
	if (effectiveConfig.hasRedirect) // Si la configuración global o la location tienen un redirect, devolvemos un error 301 Moved Permanently con la cabecera Location apuntando a la nueva URL.
		return createRedirectResponse(effectiveConfig.redirectCode, effectiveConfig.redirectTarget);
	if (!isMethodAllowed(request, location)) // Si no se permite el método, devolvemos un error 405 Method Not Allowed.
	{
		HTTPException e(METHOD_NOT_ALLOWED, false);
		e.addHeader("Allow", getAllowedMethods(location));
		throw e;
	}
	if (request.getMethod() == GET || request.getMethod() == HEAD) // HEAD se atiende igual que GET, pero la respuesta se enviará sin body (ver prepareResponseForSending).
		return handleGet(request, effectiveConfig, fileFd, fileSize);
	if (request.getMethod() == POST)
		return handlePost(request, effectiveConfig);
	if (request.getMethod() == DELETE)
		return handleDelete(request, effectiveConfig);
	throw HTTPException(NOT_IMPLEMENTED, false);
}

/**
 * Handles a GET request.
 * 
 * @param request The HTTP request.
 * @param effectiveConfig The effective configuration.
 * @param fileFd The file descriptor of the file to be sent.
 * @param fileSize The size of the file to be sent.
 * @return The HTTP response.
 */
HTTPResponse Server::handleGet(const HTTPRequest &request, const EffectiveConfig &effectiveConfig, int &fileFd, size_t &fileSize)
{
	std::string srcPath;
	struct stat fileInfo;

	DEBUG_OUT << MAGENTA << "Handling GET request for path: " << request.getPath() << RESET << std::endl;
	if (!pathUtils::normalizePath(effectiveConfig.root, request.getPath(), srcPath))// Normalizamos el path de la petición para que no pueda acceder a directorios superiores al root configurado en caso de que la ruta venga con ".." o ".". Si no se puede normalizar el path (devolvió false), devolvemos un error 403 Forbidden.
		throw HTTPException(FORBIDDEN, false);
	DEBUG_OUT << "ROOT: " << effectiveConfig.root << std::endl;
	DEBUG_OUT << "PATH: " << request.getPath() << std::endl;
	DEBUG_OUT << "SRC: " << srcPath << std::endl;
	if (stat(srcPath.c_str(), &fileInfo) == -1) // Si stat ha dado error...
	{
		if (errno == ENOENT) // Si el error es que no existe el fichero o directorio, devolvemos un error 404 Not Found.
			throw HTTPException(NOT_FOUND, false);
		if (errno == EACCES) // Si el error es que no tenemos permisos para acceder al fichero o directorio, devolvemos un error 403 Forbidden.
			throw HTTPException(FORBIDDEN, false);
		throw HTTPException(INTERNAL_SERVER_ERROR, false); // Si el error es otro, devolvemos un error 500 Internal Server Error.
	}
	if (S_ISREG(fileInfo.st_mode)) // Si es un fichero regular, prepararemos la respuesta sin body pero con el fd del fichero abierto para poder enviarlo posteriormente. Esto es importante porque el fichero puede ser muy grande y no queremos cargarlo todo en memoria, sino enviarlo en trozos.
	{
		fileSize = static_cast<size_t>(fileInfo.st_size); // Obtenenos de fileInfo el tamaño del fichero y lo guardamos en fileSize para poder generar la cabecera Content-Length de la respuesta sin tener que leer todo el fichero y para posteriormente saber que cantidad del fichero hemos envidado.
		return createFileResponse(srcPath, fileSize, fileFd); // Creamos la respuesta con el fichero a enviar y devolvemos la respuesta. La función createFileResponse se encargará de abrir el fichero y devolver el file descriptor del mismo en fileFd para poder enviarlo posteriormente.
	}
	else if (S_ISDIR(fileInfo.st_mode)) // SI es un directorio,
	{
		if (request.getPath()[request.getPath().length() - 1] != '/') // Si la ruta no termina en '/', devolvemos un error 301 Moved Permanently con la cabecera Location apuntando a la nueva URL con '/' al final.
			return createRedirectResponse(MOVED_PERMANENTLY, request.getPath() + "/");
		else // Si la ruta termina en '/', buscamos el index del directorio y lo devolvemos como respuesta.
		{
			// Añadimos el index al path del directorio para obtener el path completo del fichero index.
			std::string srcPathIndex = srcPath; 
			if (srcPathIndex[srcPathIndex.length() - 1] != '/')
				srcPathIndex += "/";
			srcPathIndex += effectiveConfig.index;
			if (stat(srcPathIndex.c_str(), &fileInfo) == -1) // Si stat ha dado error...
			{
				if (errno == ENOENT) // El archivo index configurado no existe.
				{
					if (effectiveConfig.autoindex) // Si la configuración efectiva tiene autoindex activado, generamos un listado de los ficheros del directorio y lo devolvemos como respuesta.
						return createAutoIndexResponse(srcPath, request.getPath());
					else
						throw HTTPException(NOT_FOUND, false); // IMP AQUI nginx devuelve 403 Forbidden si no encuentra el index y no tiene autoindex activado. CAMBIADO!!!! ELTESTER HA DICHO QUE DEVUELVE 404 NOT FOUND. Por lo que devolvemos un error 404 Not Found.
				}
				if (errno == EACCES) // Si el error es que no tenemos permisos para acceder al fichero o directorio, devolvemos un error 403 Forbidden.
					throw HTTPException(FORBIDDEN, false);
				throw HTTPException(INTERNAL_SERVER_ERROR, false); // Si el error es otro, devolvemos un error 500 Internal Server Error.
			}
			if (S_ISREG(fileInfo.st_mode)) // Si es un fichero regular, prepararemos la respuesta sin body pero con el fd del fichero abierto para poder enviarlo posteriormente. Esto es importante porque el fichero puede ser muy grande y no queremos cargarlo todo en memoria, sino enviarlo en trozos.
			{
				fileSize = static_cast<size_t>(fileInfo.st_size); // Obtenenos de fileInfo el tamaño del fichero y lo guardamos en fileSize para poder generar la cabecera Content-Length de la respuesta sin tener que leer todo el fichero y para posteriormente saber que cantidad del fichero hemos envidado.
				return createFileResponse(srcPathIndex, fileSize, fileFd); // Creamos la respuesta con el fichero a enviar y devolvemos la respuesta. La función createFileResponse se encargará de abrir el fichero y devolver el file descriptor del mismo en fileFd para poder enviarlo posteriormente.
			}
			throw HTTPException(FORBIDDEN, false);
		}
	}
	throw HTTPException(FORBIDDEN, false);
}

HTTPResponse Server::handleDelete(const HTTPRequest &request, const EffectiveConfig &effectiveConfig)
{
	std::string srcPath;
	struct stat fileInfo;

	// 1. Normalizar el path de la petición y construir la ruta juntandolo con root.
	if (!pathUtils::normalizePath(effectiveConfig.root, request.getPath(), srcPath))// Normalizamos el path de la petición para que no pueda acceder a directorios superiores al root configurado en caso de que la ruta venga con ".." o ".". Si no se puede normalizar el path (devolvió false), devolvemos un error 403 Forbidden.
		throw HTTPException(FORBIDDEN, false);
	DEBUG_OUT << "ROOT: " << effectiveConfig.root << std::endl;
	DEBUG_OUT << "PATH: " << request.getPath() << std::endl;
	DEBUG_OUT << "SRC: " << srcPath << std::endl;
	// 2. Comprobar si el fichero o directorio existe y si tenemos permisos para acceder a él.
	if (stat(srcPath.c_str(), &fileInfo) == -1) // Si stat ha dado error...
	{
		if (errno == ENOENT) // Si el error es que no existe el fichero o directorio, devolvemos un error 404 Not Found.
			throw HTTPException(NOT_FOUND, false);
		if (errno == EACCES) // Si el error es que no tenemos permisos para acceder al fichero o directorio, devolvemos un error 403 Forbidden.
			throw HTTPException(FORBIDDEN, false);
		throw HTTPException(INTERNAL_SERVER_ERROR, false); // Si el error es otro, devolvemos un error 500 Internal Server Error.
	}
	// 3. Si no es un fichero regular, devolvemos un error 403 Forbidden. No se permite eliminar directorios.
	if (!S_ISREG(fileInfo.st_mode))
		throw HTTPException(FORBIDDEN, false);
	
	// 4. Intenrar eliminar el archivo.
	if (std::remove(srcPath.c_str()) != 0)
	{
		if (errno == ENOENT) // Si no existe el fichero, devolvemos un error 404 Not Found.
			throw HTTPException(NOT_FOUND, false);
		// Si no tenemos permisos suficientes para eliminar el fichero (EACCES),
		// si el sistema prohíbe la operación por alguna restricción (EPERM),
		// o si el sistema de archivos está montado en modo de solo lectura (EROFS),
		// devolvemos un error 403 Forbidden.
		if (errno == EACCES || errno == EPERM || errno == EROFS) // IMPORTANTE: Podemos usar errno porque no es sobre una accion read o write que estan prohibidas por el subject.
			throw HTTPException(FORBIDDEN, false);
		throw HTTPException(INTERNAL_SERVER_ERROR, false);
	}
	HTTPResponse response;
	response.setStatusCode(NO_CONTENT);
	response.setStatusMessage(getStatusMessage(NO_CONTENT));
	return response;
}

/**
 * Checks if the request method is allowed for the given location. 
 * If no location exists or no methods are explicitly configured, only GET is allowed by default.
 * If the location has defined allowed methods, it checks if the request method is in the set of allowed methods.
 * 
 * @param request The HTTP request.
 * @param location The location to check.
 * @return true if the method is allowed, false otherwise.
 */
bool Server::isMethodAllowed(const HTTPRequest &request, const Location *location)
{
	if (location == NULL || !location->hasAllowedMethods()) //Si no se encontró location para la petición o si la location encontrada no tiene metodos definidos, entonces solo admitimos GET por defecto.
		return (request.getMethod() == GET);
	const std::set<HTTPMethod> &allowedMethods = location->getAllowedMethods(); // SI existen methods definidos en la location, comprobamos si el metodo de la peticion esta en el set de metodos permitidos.
	return (allowedMethods.find(request.getMethod()) != allowedMethods.end());
}

/**
 * Creates an HTTP response with the specified status code, content type, and body.
 * 
 * @param statusCode The HTTP status code.
 * @param contentType The content type of the response.
 * @param body The body content of the response.
 * @return The created HTTP response.
 */
HTTPResponse Server::createResponse(HTTPStatus statusCode, const std::string &contentType,
									const std::string &body)
{
	HTTPResponse response;
	std::string statusMessage = getStatusMessage(statusCode);

	std::ostringstream lengthstream;
	lengthstream << body.length();

	response.setStatusCode(statusCode);
	response.setStatusMessage(statusMessage);
	response.setHeader("Content-Type", contentType);
	response.setHeader("Content-Length", lengthstream.str());
	response.setBody(body);
	return response;
}

/**
 * Creates an error HTTP response with the specified status code.
 * 
 * @param statusCode The HTTP status code.
 * @param config The configuration object.
 * @param fileFd The file descriptor of the file being served.
 * @param fileSize The size of the file being served.
 * @return The created HTTP response.
 */
HTTPResponse Server::createErrorResponse(const HTTPException &e, const Config *config, int &fileFd, size_t &fileSize)
{
	HTTPStatus statusCode = static_cast<HTTPStatus>(e.getStatusCode());
	HTTPResponse response;

	fileFd = -1;
	fileSize = 0;

	if (config != NULL && !config->getErrorPage(statusCode).empty()) // Si hay una pagina predeterminada configurada para este error, la usamos. Si no hay, usamos la pagina de error predeterminada.
	{
		std::string errorPagePath = config->getRoot() + config->getErrorPage(statusCode);
		struct stat fileInfo;

		if (stat(errorPagePath.c_str(), &fileInfo) == 0 && S_ISREG(fileInfo.st_mode) && fileInfo.st_size >= 0) // Si stat() no falla, el archivo es regular y su tamaño es válido, usamos la página de error personalizada.
		{
			fileSize = static_cast<size_t>(fileInfo.st_size); // Obtenemos de fileInfo el tamaño del fichero y lo guardamos en fileSize para poder generar la cabecera Content-Length de la respuesta sin tener que leer todo el fichero y para posteriormente saber que cantidad del fichero hemos envidado.
			try
			{
				response = createFileResponse(errorPagePath, fileSize, fileFd); //creamos la respuesta con el fichero de error a enviar y devolvemos la respuesta. La función createFileResponse se encargará de abrir el fichero y devolver el file descriptor del mismo en fileFd para poder tenerlo fuera de la funcion.
				response.setStatusCode(statusCode);
				response.setStatusMessage(getStatusMessage(statusCode));
			}
			catch (const HTTPException &) // Si ocurre un error al abrir el archivo de error personalizado, usamos la página de error predeterminada, dejando los valores de fileFd y fileSize en -1 y 0 respectivamente para indicar que no hay archivo a enviar.
			{
				fileFd = -1;
				fileSize = 0;
				response = createDefaultErrorPage(statusCode);
			}
		}
		else // Si stat() falla, el archivo no es regular o su tamaño no es válido, usamos la predeterminada.
			response = createDefaultErrorPage(statusCode);
	}
	else // Si no hay página personalizada configurada, usamos la predeterminada.
		response = createDefaultErrorPage(statusCode);
	if (e.getCloseConnection()) // SI es necesario cerrar la conexión, añadimos el header Connection: close a la respuesta para indicarle al cliente que cierre la conexión después de recibir la respuesta.
		response.setHeader("Connection", "close");
	const std::map<std::string, std::string> &headers = e.getHeaders(); // Añadimos los headers adicionales de la excepción a la respuesta. Esto es importante porque algunos errores pueden requerir headers adicionales para que el cliente los interprete correctamente.
	for (std::map<std::string, std::string>::const_iterator it = headers.begin(); it != headers.end(); ++it)
		response.setHeader(it->first, it->second);
	return response;
}

/**
 * Creates a default error page for the specified status code.
 *
 * @param statusCode The HTTP status code.
 * @return The created HTTP response.
 */
HTTPResponse Server::createDefaultErrorPage(HTTPStatus statusCode)
{
	std::ostringstream bodyStream;

	bodyStream << "<!DOCTYPE html>\n"
		<< "<html lang=\"es\">\n"
		<< "<head>\n"
		<< "    <meta charset=\"UTF-8\">\n"
		<< "    <meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n"
		<< "    <title>" << statusCode << " - " << getStatusMessage(statusCode) << "</title>\n"
		<< "    <style>\n"
		<< "        body {\n"
		<< "            font-family: Arial, sans-serif;\n"
		<< "            background-color: #f4f4f4;\n"
		<< "            color: #333;\n"
		<< "            display: flex;\n"
		<< "            justify-content: center;\n"
		<< "            align-items: center;\n"
		<< "            min-height: 100vh;\n"
		<< "            margin: 0;\n"
		<< "        }\n"
		<< "        .error-container {\n"
		<< "            text-align: center;\n"
		<< "            background-color: white;\n"
		<< "            padding: 40px;\n"
		<< "            border-radius: 8px;\n"
		<< "            box-shadow: 0 2px 10px rgba(0, 0, 0, 0.1);\n"
		<< "            max-width: 500px;\n"
		<< "            margin: 20px;\n"
		<< "        }\n"
		<< "        h1 {\n"
		<< "            font-size: 64px;\n"
		<< "            margin: 0;\n"
		<< "            color: #d9534f;\n"
		<< "        }\n"
		<< "        h2 {\n"
		<< "            margin-top: 10px;\n"
		<< "            font-weight: normal;\n"
		<< "        }\n"
		<< "        p {\n"
		<< "            color: #666;\n"
		<< "            line-height: 1.5;\n"
		<< "        }\n"
		<< "    </style>\n"
		<< "</head>\n"
		<< "<body>\n"
		<< "    <div class=\"error-container\">\n"
		<< "        <h1>" << statusCode << "</h1>\n"
		<< "        <h2>" << getStatusMessage(statusCode) << "</h2>\n"
		<< "        <p>" << getErrorDescription(statusCode) << "</p>\n"
		<< "    </div>\n"
		<< "</body>\n"
		<< "</html>\n";

	return createResponse(statusCode, "text/html; charset=UTF-8", bodyStream.str());
}

/**
 *  Creates an HTTP redirect response based on the specified location.
 * @param statusCode The HTTP status code for the redirect (e.g., 301, 302).
 * @param redirectTarget The target URL to which the client should be redirected.
 * @return The created HTTP response.
 */
HTTPResponse Server::createRedirectResponse(HTTPStatus statusCode, const std::string &redirectTarget)
{
	HTTPResponse response;
	response.setStatusCode(statusCode);
	response.setStatusMessage(getStatusMessage(statusCode));
	response.setHeader("Location", redirectTarget);
	response.setHeader("Content-Length", "0");
	return response;
}

/**
 * Generates an autoindex page for the specified source path and request path.
 *
 * @param srcPath The source path of the directory for which to generate the autoindex page.
 * @param requestPath The path of the request.
 * @return The generated autoindex page.
 */
HTTPResponse Server::createAutoIndexResponse(const std::string &srcPath, const std::string &requestPath)
{
	DEBUG_OUT << YELLOW << "Generating autoindex for path: " << srcPath << RESET << std::endl;
	std::string body = AutoIndex::generateBody(srcPath, requestPath);
	return createResponse(OK, "text/html", body);
}

/**
 * Creates an HTTP file response for the specified source path and file size.
 *
 * @param srcPath The source path of the file.
 * @param fileSize The size of the file.
 * @param fileFd The file descriptor of the opened file.
 * @return The created HTTP response.
 */
HTTPResponse Server::createFileResponse(const std::string &srcPath, size_t fileSize, int &fileFd)
{
	HTTPResponse response;
	std::ostringstream lengthStream;

	lengthStream << fileSize;

	response.setStatusCode(OK);
	response.setStatusMessage(getStatusMessage(OK));
	response.setHeader("Content-Type", getContentType(srcPath));
	response.setHeader("Content-Length", lengthStream.str());

	int fd = open(srcPath.c_str(), O_RDONLY);
	if (fd == -1)
	{
		if (errno == ENOENT)
			throw HTTPException(NOT_FOUND, false);
		if (errno == EACCES)
			throw HTTPException(FORBIDDEN, false);
		throw HTTPException(INTERNAL_SERVER_ERROR, false);
	}
	fileFd = fd;
	return response;
}

void Server::prepareResponseForSending(Client &client, const HTTPResponse &response, int &fileFd, size_t fileSize)
{
	// En una respuesta a HEAD no se envía body, pero sí las mismas cabeceras que enviaría GET (incluido Content-Length).
	if (client.getRequest().getMethod() == HEAD)
	{
		if (fileFd != -1) // El cuerpo del fichero no se enviaría, así que cerramos el descriptor abierto para no dejarlo colgado.
		{
			close(fileFd);
			fileFd = -1;
		}
		client.getSendBuffer() = response.serializeWithoutBody();
		return;
	}
	if (fileFd != -1) // Si hay un fichero a enviar, generamos la cabecera de la respuesta sin el body y lo guardamos en el buffer de envio del cliente. El body se enviará directamente desde el fichero para no cargarlo en memoria.
	{
		client.getSendBuffer() = response.serializeWithoutBody(); // Si hay un fichero a enviar, generamos la cabecera de la respuesta sin el body y lo guardamos en el buffer de envio del cliente. El body se enviará directamente desde el fichero para no cargarlo en memoria.
		client.setFile(fileFd, fileSize);
		fileFd = -1;
	}
	else // Si no hay un fichero a enviar, generamos la cabecera de la respuesta con el body y lo guardamos en el buffer de envio del cliente.
		client.getSendBuffer() = response.serialize();
}

/**
 * Gets the allowed methods for a given location:
 * If the location is NULL or has no allowed methods defined, it returns "GET" as the default allowed method.
 * If the location has allowed methods defined, it returns a string containing the allowed methods, separated by commas.
 *
 * @param location The location for which to get the allowed methods.
 * @return A string containing the allowed methods, separated by commas.
 */
std::string Server::getAllowedMethods(const Location *location) const
{
	if (location == NULL || !location->hasAllowedMethods())
		return "GET";

	const std::set<HTTPMethod> &allowedMethods = location->getAllowedMethods();
	std::string result;

	for (std::set<HTTPMethod>::const_iterator it = allowedMethods.begin();
		 it != allowedMethods.end(); ++it)
	{
		if (!result.empty())
			result += ", ";
		result += HTTPMethodToString(*it);
	}

	return result;
}

/**
 * Comprueba si la peticion se dirige a un CGI y, si es asi, lo arranca.
 * La respuesta no se genera aqui: el CGI queda pendiente en _cgiHandlers y el
 * runLoop() lo vigila con poll() hasta que termine (asi el servidor nunca se
 * bloquea esperando al script).
 *
 * @param client El cliente de la peticion (su HTTPRequest ya esta parseada).
 * @param config La configuracion valida para este cliente.
 * @return true si se ha arrancado un CGI (la respuesta queda pendiente),
 *         false si la peticion no es CGI y debe seguir el flujo normal.
 * @throws HTTPException para los errores previos al arranque (404, 403, 405...).
 */
bool Server::tryStartCgi(Client &client, const Config *config)
{
	const HTTPRequest &request = client.getRequest();
	const Location *location = config->findLocation(request.getPath());

	if (location == NULL || !location->hasCgi())
		return false;

	EffectiveConfig effectiveConfig = resolveConfig(config, location);
	if (effectiveConfig.cgiExtension.empty())
		return false;

	if (!isMethodAllowed(request, location))
	{
		HTTPException e(METHOD_NOT_ALLOWED, false);
		e.addHeader("Allow", getAllowedMethods(location));
		throw e;
	}

	// La extension puede ir seguida de PATH_INFO: /cgi-bin/hello.py/extra
	size_t extPos = findCgiExtension(request.getPath(), effectiveConfig.cgiExtension);
	if (extPos == std::string::npos)
		return false; // La location admite CGI pero este recurso no es un script: GET normal.

	std::string scriptUrl = request.getPath().substr(0, extPos + effectiveConfig.cgiExtension.size());
	std::string pathInfo = request.getPath().substr(extPos + effectiveConfig.cgiExtension.size());

	std::string scriptPath;
	if (!pathUtils::normalizePath(effectiveConfig.root, scriptUrl, scriptPath))
		throw HTTPException(FORBIDDEN, false);

	struct stat fileInfo;
	if (stat(scriptPath.c_str(), &fileInfo) == -1)
	{
		if (errno == ENOENT)
			throw HTTPException(NOT_FOUND, false);
		if (errno == EACCES)
			throw HTTPException(FORBIDDEN, false);
		throw HTTPException(INTERNAL_SERVER_ERROR, false);
	}
	if (!S_ISREG(fileInfo.st_mode)) // Solo ejecutamos ficheros regulares, nunca directorios.
		throw HTTPException(FORBIDDEN, false);

	CgiHandler::Request cgiRequest;
	cgiRequest.method = HTTPMethodToString(request.getMethod());
	cgiRequest.scriptPath = scriptPath;
	cgiRequest.scriptName = scriptUrl;
	cgiRequest.pathInfo = pathInfo;
	cgiRequest.queryString = request.getQueryString();
	cgiRequest.serverProtocol = request.getVersion();
	cgiRequest.remoteAddr = getPeerAddress(client.getFd());
	cgiRequest.contentType = request.getHeader("Content-Type");
	cgiRequest.body = request.getBody();
	cgiRequest.headers = request.getHeaders();

	CgiHandler *cgi = new CgiHandler();
	if (!cgi->start(cgiRequest, effectiveConfig.cgiExecutable))
	{
		if (cgi->getState() == CgiHandler::TERMINATING)
			_cgiReapers.push_back(cgi); // El hijo ya existe; se recoge desde el loop sin bloquear.
		else
			delete cgi; // Si no llegó a hacerse fork, no hay proceso hijo que conservar.
		throw HTTPException(INTERNAL_SERVER_ERROR, true);
	}

	_cgiHandlers[client.getFd()] = cgi;
	client.setConfig(config); // Lo guardamos para que los errores del CGI (fuera ya de processNextRequest) puedan usar error_page.
	// Mientras corre el CGI no leemos mas del cliente: lo que envie se queda en el
	// buffer del socket y TCP le frena (backpressure), sin que crezca recvBuffer.
	// poll() sigue avisando de POLLHUP/POLLERR. Al terminar el CGI se pasa a POLLOUT
	// para enviar la respuesta, y entonces se vuelve a POLLIN para leer la siguiente petición.
	setPollEvent(client.getFd(), 0);
	if (cgi->getStdinFd() != -1)
		addPollFd(cgi->getStdinFd(), POLLOUT); // En GET no hay body y stdin ya se ha cerrado.
	if (cgi->getStdoutFd() != -1)
		addPollFd(cgi->getStdoutFd(), POLLIN);
	return true;
}

/**
 * Busca la extension CGI dentro del path de la peticion.
 * Solo la acepta si termina el path o va seguida de '/', para poder
 * distinguirla de un trozo de nombre y soportar PATH_INFO
 * (ej: "/cgi-bin/hello.py/extra" -> extension valida, PATH_INFO "/extra").
 *
 * @param path El path de la peticion.
 * @param extension La extension configurada (ej: ".py").
 * @return La posicion donde empieza la extension, o std::string::npos.
 */
size_t Server::findCgiExtension(const std::string &path, const std::string &extension) const
{
	size_t pos = path.find(extension);
	while (pos != std::string::npos)
	{
		size_t end = pos + extension.size();
		if (end == path.size() || path[end] == '/')
			return pos;
		pos = path.find(extension, pos + 1);
	}
	return std::string::npos;
}

/**
 * Obtiene la IP del cliente conectado a un socket.
 *
 * @param clientSocket El socket del cliente.
 * @return La IP en texto, o cadena vacia si no se puede obtener.
 */
std::string Server::getPeerAddress(int clientSocket) const
{
	struct sockaddr_in addr;
	socklen_t addrLen = sizeof(addr);
	if (getpeername(clientSocket, (struct sockaddr *)&addr, &addrLen) < 0)
		return "";
	return inet_ntoa(addr.sin_addr);
}

/**
 * Añade un fd al vector de poll() con los eventos indicados.
 */
void Server::addPollFd(int fd, short events)
{
	struct pollfd pfd;
	pfd.fd = fd;
	pfd.events = events;
	pfd.revents = 0;
	_pollFds.push_back(pfd);
}

/**
 * Marca un fd como eliminado del vector de poll(). No lo borra en el acto
 * para no invalidar indices durante el recorrido; cleanupDisconnectedClients()
 * lo elimina al final de la vuelta del bucle.
 */
void Server::removePollFd(int fd)
{
	for (size_t i = 0; i < _pollFds.size(); ++i)
	{
		if (_pollFds[i].fd == fd)
		{
			_pollFds[i].fd = -1;
			return;
		}
	}
}

/**
 * Busca a que cliente pertenece un fd de CGI (stdin o stdout).
 *
 * @param fd El fd del pipe.
 * @param clientFd Se rellena con el fd del cliente dueño del CGI.
 * @param isStdin Se rellena a true si el fd es el stdin del CGI, es decir si esta listo para que le enviemos datos (body de la peticion). Se rellena a false si el fd es el stdout del CGI, es decir si esta listo para que le leamos datos (salida del script).
 * @return El handler del CGI, o NULL si el fd no pertenece a ningun CGI.
 */
CgiHandler *Server::getCgiByFd(int fd, int &clientFd, bool &isStdin)
{
	for (std::map<int, CgiHandler *>::iterator it = _cgiHandlers.begin(); it != _cgiHandlers.end(); ++it)
	{
		if (it->second->getStdinFd() == fd)
		{
			clientFd = it->first;
			isStdin = true;
			return it->second;
		}
		if (it->second->getStdoutFd() == fd)
		{
			clientFd = it->first;
			isStdin = false;
			return it->second;
		}
	}
	return NULL;
}

/**
 * Gestiona un evento de poll() sobre un fd de CGI.
 *
 * Los errores se lanzan como HTTPException (igual que en processNextRequest) y
 * se capturan aqui, en un unico punto: failCgi() descarta el CGI y responde con
 * la pagina de error configurada (error_page) o la predeterminada.
 * CgiHandler no lanza HTTPException: solo informa de su estado y es Server quien
 * decide el error HTTP.
 */
void Server::handleCgiEvent(int fd, short revents, int clientFd, bool isStdin)
{
	std::map<int, CgiHandler *>::iterator it = _cgiHandlers.find(clientFd);
	if (it == _cgiHandlers.end())
		return;
	CgiHandler *cgi = it->second;

	try
	{
		if (revents & POLLNVAL)
			throw HTTPException(INTERNAL_SERVER_ERROR, false);

		if (isStdin)
		{
			// El CGI puede cerrar su stdin antes de que terminemos de enviar el body.
			// En este extremo de escritura suele notificarse con POLLERR; contemplamos
			// POLLHUP como caso defensivo. Cerramos y retiramos el fd, pero no el proceso.
			if (revents & (POLLHUP | POLLERR))
			{
				cgi->closeStdin();
				removePollFd(fd);
				return;
			}
			if (revents & POLLOUT)
			{
				if (cgi->writeToStdin() == CgiHandler::STDIN_WRITE_FAILED)
					throw HTTPException(INTERNAL_SERVER_ERROR, false);
			}
			if (cgi->getStdinFd() == -1) // El body ya se ha enviado entero (o no habia body).
				removePollFd(fd);
			return;
		}

		if (revents & (POLLIN | POLLHUP)) //El POLLHUP se puede dar si el CGI ha terminado de escribir la salida y ha cerrado el pipe, pero aun no ha terminado el proceso. Por eso, como puede haber salida pendiente de leer, no podemos asumir que el CGI ha terminado y debemos seguir leyendo hasta que nos devuelva 0 bytes (EOF).
			cgi->readFromStdout();

		if (cgi->getStdoutFd() == -1) // Salida completa (EOF o Content-Length alcanzado) o error al guardarla: dejamos de vigilar el pipe.
			removePollFd(fd);

		if (cgi->getOutputError() == CgiHandler::OUTPUT_TOO_LARGE) // El CGI devuelve mas de lo que aceptamos guardar.
			throw HTTPException(BAD_GATEWAY, false);
		if (cgi->getOutputError() == CgiHandler::OUTPUT_STORAGE_FAILED) // No se ha podido crear o escribir el fichero temporal.
			throw HTTPException(INTERNAL_SERVER_ERROR, false);

		if (cgi->isComplete()) // Respondemos ya, aunque el proceso hijo siga vivo.
		{
			finishCgi(clientFd); // Puede lanzar HTTPException (salida vacia o Status invalido).
			return;
		}

		if (revents & POLLERR)
			throw HTTPException(INTERNAL_SERVER_ERROR, false);
	}
	catch (const HTTPException &e)
	{
		failCgi(clientFd, e);
	}
}

/**
 * Construye la respuesta HTTP a partir de la salida cruda del CGI y la deja
 * lista para enviarse al cliente. El handler pasa a _cgiReapers: el hijo puede
 * seguir vivo y hacer delete aqui bloquearia el loop esperandolo.
 *
 * @throws HTTPException si la salida esta vacia o no es valida. Se lanza antes
 *         de desvincular el handler, para que failCgi() lo limpie.
 */
void Server::finishCgi(int clientFd)
{
	std::map<int, CgiHandler *>::iterator it = _cgiHandlers.find(clientFd);
	if (it == _cgiHandlers.end())
		return;
	CgiHandler *cgi = it->second;
	if (cgi->getStdinFd() != -1) // El CGI ya ha respondido: no hace falta enviarle el resto del body.
	{
		removePollFd(cgi->getStdinFd());
		cgi->closeStdin();
	}

	if (!cgi->hasOutput()) // Sin salida lo mas probable es que execve fallara (script inexistente, interprete no encontrado...).
		throw HTTPException(INTERNAL_SERVER_ERROR, false);
	HTTPResponse response = buildCgiResponse(*cgi);

	_cgiHandlers.erase(it);
	_cgiReapers.push_back(cgi);

	std::map<int, Client>::iterator clientIt = _clients.find(clientFd);
	if (clientIt == _clients.end())
		return; // No deberia ocurrir (disconnectClient() ya llama a cleanupCgi()). Si pasara, el fichero temporal lo cierra el destructor del handler al recogerlo. (preventivo)
	// Body grande: se envia desde el fichero temporal, igual que un fichero estatico.
	// El fd pasa al Client (lo cierra el); el handler ya no lo toca.
	int fileFd = -1;
	size_t fileSize = 0;
	if (cgi->hasBodyFile())
	{
		fileFd = cgi->releaseBodyFd();
		fileSize = cgi->getBodySize();
	}
	clientIt->second.setLastActivity(time(NULL)); // El timeout del cliente vuelve a contar desde aqui (mientras corria el CGI no se aplicaba).
	prepareResponseForSending(clientIt->second, response, fileFd, fileSize);
	setPollEvent(clientFd, POLLOUT);
}

/**
 * Responde al cliente con un error y descarta el CGI en curso.
 * cleanupCgi() es idempotente: si el handler ya no esta en _cgiHandlers no hace nada.
 */
void Server::failCgi(int clientFd, const HTTPException &e)
{
	cleanupCgi(clientFd);
	sendCgiError(clientFd, e);
}

/**
 * Prepara la respuesta de error de un CGI para el cliente, respetando las
 * error_page del servidor virtual guardado al lanzar el CGI.
 * El HTTPException no se lanza: solo describe el error (codigo, cierre de
 * conexion y cabeceras extra) para reutilizar createErrorResponse().
 */
void Server::sendCgiError(int clientFd, const HTTPException &e)
{
	std::map<int, Client>::iterator clientIt = _clients.find(clientFd);
	if (clientIt == _clients.end())
		return; // El cliente se ha desconectado mientras corria el CGI.
	Client &client = clientIt->second;
	int fileFd = -1;
	size_t fileSize = 0;
	HTTPResponse response = createErrorResponse(e, client.getConfig(), fileFd, fileSize);
	client.setLastActivity(time(NULL)); // El timeout del cliente vuelve a contar desde aqui (mientras corria el CGI no se aplicaba).
	prepareResponseForSending(client, response, fileFd, fileSize);
	if (e.getCloseConnection())
		client.setKeepAlive(false);
	setPollEvent(clientFd, POLLOUT);
}

/**
 * Desvincula el CGI del cliente y lo conserva hasta recoger el proceso.
 */
void Server::cleanupCgi(int clientFd)
{
	std::map<int, CgiHandler *>::iterator it = _cgiHandlers.find(clientFd);
	if (it == _cgiHandlers.end())
		return;
	CgiHandler *cgi = it->second;
	int stdinFd = cgi->getStdinFd();
	int stdoutFd = cgi->getStdoutFd();
	if (stdinFd != -1)
		removePollFd(stdinFd);
	if (stdoutFd != -1)
		removePollFd(stdoutFd);
	cgi->requestTermination(); // El cierre es asíncrono para no bloquear el loop del servidor.
	_cgiHandlers.erase(it);
	_cgiReapers.push_back(cgi);
}

/**
 * Revisa todos los CGI en curso y mata los que hayan superado el timeout,
 * respondiendo 504 Gateway Timeout al cliente.
 */
void Server::checkCgiTimeouts()
{
	std::map<int, CgiHandler *>::iterator it = _cgiHandlers.begin();
	while (it != _cgiHandlers.end())
	{
		int clientFd = it->first;
		CgiHandler *cgi = it->second;
		int stdinFd = cgi->getStdinFd(); // Los guardo antes: checkTimeout() cierra los fds si expira.
		int stdoutFd = cgi->getStdoutFd();
		std::map<int, CgiHandler *>::iterator current = it++;

		if (!cgi->checkTimeout())
			continue;

		if (stdinFd != -1)
			removePollFd(stdinFd);
		if (stdoutFd != -1)
			removePollFd(stdoutFd);
		_cgiReapers.push_back(cgi); // El 504 se envia ahora; la recogida del hijo sigue en segundo plano.
		_cgiHandlers.erase(current);

		sendCgiError(clientFd, HTTPException(GATEWAY_TIMEOUT, false)); //GATEWAY_TIMEOUT significa que el CGI ha tardado demasiado en responder y se ha agotado el tiempo de espera. Se envia un error 504 al cliente.
	}
}

/**
 * Recoge en segundo plano los procesos CGI ya desvinculados de su cliente.
 */
void Server::checkCgiProcesses()
{
	for (size_t i = 0; i < _cgiReapers.size();) // CGIs a los que ya se respondió (o cuyo cliente se desconectó), pero cuyo proceso aún debemos recoger
	{
		if (_cgiReapers[i]->checkTermination()) // Si ya ha sido recogido o ya no existe, lo borramos de la lista de reapers. Esto evita que se acumulen objetos CgiHandler de procesos ya terminados.
		{
			delete _cgiReapers[i]; // Se libera el handler solo despues de recoger al hijo.
			_cgiReapers.erase(_cgiReapers.begin() + i);
		}
		else
			++i; // Solo avanzamos el iterador si no borramos el elemento, para no saltarnos ninguno.
	}
}

/**
 * Separa la salida del CGI en cabeceras + body y construye la HTTPResponse.
 * Si el script manda "Status: NNN ..." se usa ese codigo; si no, 200 OK.
 * El Content-Length siempre se recalcula con el body real.
 */
HTTPResponse Server::buildCgiResponse(CgiHandler &cgi)
{
	std::map<std::string, std::string> cgiHeaders;
	std::string body; // Vacio si el body esta en fichero temporal (se envia desde finishCgi()).
	cgi.getOutput(cgiHeaders, body);

	HTTPResponse response;
	HTTPStatus status = OK;
	bool invalidStatus = false;
	bool hasContentType = false;

	for (std::map<std::string, std::string>::const_iterator it = cgiHeaders.begin(); it != cgiHeaders.end(); ++it)
	{
		std::string key = stringUtils::toLowerString(it->first);
		if (key == "status")
		{
			std::istringstream statusStream(it->second);
			std::string codeText;

			if (statusStream >> codeText &&
				codeText.size() == 3 &&
				codeText.find_first_not_of("0123456789") == std::string::npos)
			{
				int code = (codeText[0] - '0') * 100
						+ (codeText[1] - '0') * 10
						+ (codeText[2] - '0');

				if (code >= 100 && code <= 599)
					status = static_cast<HTTPStatus>(code);
				else
					invalidStatus = true;
			}
			else
				invalidStatus = true;
			continue;
		}
		if (key == "content-type")
			hasContentType = true;
		if (key == "content-length") // No nos fiamos del que diga el script: lo recalculamos.
			continue;
		response.setHeader(it->first, it->second);
	}

	if (invalidStatus)
		throw HTTPException(INTERNAL_SERVER_ERROR, false); // Se captura en handleCgiEvent() y se responde con error_page.

	response.setStatusCode(status);
	response.setStatusMessage(getStatusMessage(status));
	if (!hasContentType)
		response.setHeader("Content-Type", "text/html");

	std::ostringstream lengthStream;
	lengthStream << (cgi.hasBodyFile() ? cgi.getBodySize() : body.size());
	response.setHeader("Content-Length", lengthStream.str());
	if (!cgi.hasBodyFile())
		response.setBody(body);
	return response;
}

/**
 * Gets the server socket object corresponding to the given file descriptor.
 * 
 * @param fd The file descriptor of the server socket.
 * @return A pointer to the ServerSocket object, or NULL if not found.
 */
ServerSocket *Server::getServerSocketByFd(int fd) //devolvemos un puntero porque asi podemos devolver NULL si no encontramos el socket, y si devolvieramos una referencia no podriamos devolver NULL.
{
	for (size_t i = 0; i < _serverSockets.size(); ++i)
	{
		if (_serverSockets[i].getserverSocketFd() == fd)
			return &_serverSockets[i];
	}
	return NULL;
}

/**
 * Compares two interface strings to determine if they are the same. It also considers "localhost" and "127.0.0.1" as equivalent interfaces.
 * 
 * @param interface1 The first interface string.
 * @param interface2 The second interface string.
 * @return True if the interfaces are the same, false otherwise.
 */
bool Server::sameInterface(const std::string &interface1, const std::string &interface2) const
{
	if (interface1 == interface2)
		return true;
	if (interface1 == "localhost" && interface2 == "127.0.0.1")
		return true;
	if (interface1 == "127.0.0.1" && interface2 == "localhost")
		return true;
	return false;
}

/**
 * Finds a server socket corresponding to the given listen configuration.
 * 
 * @param listen The listen configuration to search for.
 * @return A pointer to the ServerSocket object, or NULL if not found.
 */
ServerSocket *Server::findServerSocket(const Listen &listen)
{
	for (size_t i = 0; i < _serverSockets.size(); ++i)
	{
		const Listen &serverSocketListen = _serverSockets[i].getListen();

		// Si el puerto es diferente, no puede ser el mismo socket.
		if (listen.getPort() != serverSocketListen.getPort())
			continue;

		// Misma interfaz y mismo puerto porque al llegar aqui ya hemos comprobado que el puerto es el mismo. Entonces comparamos las interfaces
		if (sameInterface(listen.getInterface(), serverSocketListen.getInterface()))
			return &_serverSockets[i];

		// Si ambos tienen el mismo puerto pero uno de los dos es interfaz 0.0.0.0, ese pasa a será el devuelto para modificarlo y hacerlo el serversocket con cubra a los demoas con ese puerto.
		// Si listen.getInterface() == "0.0.0.0" el que devolvemos será el que modificaremos.
		// Si serverSocketListen.getInterface() == "0.0.0.0" el que devolvemos sólo le añadiremos el nuevo config al map porque significa que el 0.0.0.0 ya existía.
		if (listen.getInterface() == "0.0.0.0" ||
			serverSocketListen.getInterface() == "0.0.0.0")
			return &_serverSockets[i];
	}
	return NULL;
}

/**
 * Determines the content type based on the file extension of the given path.
 * 
 * @param path The file path to analyze.
 * @return The corresponding content type as a string.
 */
std::string Server::getContentType(const std::string &path) const
{
	size_t pos = path.find_last_of('.');
	if (pos == std::string::npos)
		return "application/octet-stream"; // Default content type if no extension is found
	std::string extension = path.substr(pos + 1);
	if (extension == "html" || extension == "htm")
		return "text/html";
	else if (extension == "css")
		return "text/css";
	else if (extension == "js")
		return "application/javascript";
	else if (extension == "json")
		return "application/json";
	else if (extension == "jpg" || extension == "jpeg")
		return "image/jpeg";
	else if (extension == "png")
		return "image/png";
	else if (extension == "gif")
		return "image/gif";
	else if (extension == "txt")
		return "text/plain";
	else if (extension == "pdf")
		return "application/pdf";
	else if (extension == "ico")
		return "image/x-icon";
	return "application/octet-stream"; // Default content type if no extension is found
}

/**
 * Checks if a connection header contains a specific token.
 * 
 * @param connection The connection header string.
 * @param token The token to search for.
 * @return true if the token is found, false otherwise.
 */
bool Server::hasConnectionToken(const std::string &connection, const std::string &token)
{
	size_t start = 0;

	while (start < connection.size())
	{
		size_t end = connection.find(',', start);
		if (end == std::string::npos)
			end = connection.size();

		std::string current = connection.substr(start, end - start);
		current = stringUtils::trim(current);

		if (stringUtils::toLowerString(current) == token)
			return true;

		start = end + 1;
	}
	return false;
}
