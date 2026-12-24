#include "cgi/CgiHandler.hpp"
#include "stringUtils.hpp"

#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <cerrno>
#include <sstream>
#include <cctype>
#include <cstdlib>
#include <cstdio> // std::remove(): borrar el nombre del fichero temporal.
#include <ctime>

CgiHandler::CgiHandler()
	: _state(NOT_STARTED), _pid(-1), _stdinFd(-1), _stdoutFd(-1), _bodyBytesSent(0),
	  _headerSearchPos(0), _headersParsed(false), _headerless(false), _headerEnd(0),
	  _bodyStart(0), _hasContentLength(false), _expectedBodySize(0), _bodySize(0),
	  _bodyWriteFd(-1), _bodyReadFd(-1), _bodyInFile(false), _outputError(OUTPUT_OK),
	  _startTime(0)
{
}

CgiHandler::~CgiHandler()
{
	terminate();
}

/**
 * Lanzo el proceso CGI: creo los dos pipes y hago fork. Todo lo que pasa
 * dentro de cada rama del fork lo delego en runChild()/setupParent() para
 * no tener una funcion gigante donde cuesta ver que hace cada rama.
 */
bool CgiHandler::start(const Request &request, const std::string &interpreterPath)
{
	int inPipe[2];	// padre escribe -> hijo lee (stdin del hijo)
	int outPipe[2]; // hijo escribe -> padre lee (stdout del hijo)

	if (pipe(inPipe) == -1)
		return false;
	if (pipe(outPipe) == -1)
	{
		close(inPipe[0]);
		close(inPipe[1]);
		return false;
	}

	pid_t pid = fork();
	if (pid == -1)
	{
		close(inPipe[0]);
		close(inPipe[1]);
		close(outPipe[0]);
		close(outPipe[1]);
		return false;
	}

	if (pid == 0)
	{
		runChild(request, interpreterPath, inPipe, outPipe);
		// runChild() nunca vuelve: o hace execve, o termina con _exit(1).
	}

	if (!setupParent(pid, inPipe, outPipe, request))
	{
		requestTermination();
		return false;
	}
	return true;
}

/**
 * Esto solo se ejecuta en el hijo. Redirijo stdin/stdout a los pipes,
 * cierro los fds que ya no necesito, me cambio al directorio del script
 * (el subject lo exige, para que los paths relativos del script funcionen)
 * y ejecuto el interprete (o el script directamente si tiene shebang).
 */
void CgiHandler::runChild(const Request &request, const std::string &interpreterPath,
						  int inPipe[2], int outPipe[2]) const
{
	signal(SIGPIPE, SIG_DFL);

	if (dup2(inPipe[0], STDIN_FILENO) == -1)
		_exit(1);
	if (dup2(outPipe[1], STDOUT_FILENO) == -1)
		_exit(1);
	close(inPipe[0]);
	close(inPipe[1]);
	close(outPipe[0]);
	close(outPipe[1]);

	std::string scriptDir = ".";
	std::string scriptFile = request.scriptPath;
	size_t slash = request.scriptPath.find_last_of('/');
	if (slash != std::string::npos)
	{
		scriptDir = request.scriptPath.substr(0, slash);
		scriptFile = request.scriptPath.substr(slash + 1);
	}
	if (chdir(scriptDir.c_str()) == -1)
		_exit(1);

	std::vector<std::string> envStrings = buildEnv(request);
	char **envp = envToArgv(envStrings);

	std::string relativeScript = "./" + scriptFile;
	std::string execPath = interpreterPath.empty() ? relativeScript : interpreterPath;

	char *argv[3];
	argv[0] = const_cast<char *>(execPath.c_str());
	if (interpreterPath.empty())
	{
		argv[1] = NULL;
	}
	else
	{
		argv[1] = const_cast<char *>(relativeScript.c_str());
		argv[2] = NULL;
	}

	execve(execPath.c_str(), argv, envp);
	// Si llego aqui, execve ha fallado (script inexistente, sin permisos,
	// interprete no encontrado...). No hay vuelta atras posible.
	_exit(1);
}

/**
 * Esto solo se ejecuta en el padre, justo despues del fork. Cierro los
 * extremos de los pipes que le pertenecen al hijo, dejo los mios en modo
 * no bloqueante (asi lo exige el subject para cualquier fd que pase por
 * poll()) y dejo el objeto listo para que el server lo integre en su loop.
 */
bool CgiHandler::setupParent(pid_t childPid, int inPipe[2], int outPipe[2], const Request &request)
{
	close(inPipe[0]);
	close(outPipe[1]);

	_stdinFd = inPipe[1];
	_stdoutFd = outPipe[0];
	_pid = childPid;

	if (fcntl(_stdinFd, F_SETFL, O_NONBLOCK) == -1)
		return false;
	if (fcntl(_stdoutFd, F_SETFL, O_NONBLOCK) == -1)
		return false;

	_pendingBody = request.body;
	_bodyBytesSent = 0;
	_state = RUNNING;
	_startTime = time(NULL);

	// Si no hay body que mandar (GET, DELETE...), cierro stdin ya para que
	// el CGI vea EOF inmediatamente en su primera lectura.
	if (_pendingBody.empty())
		closeStdin();

	return true;
}

int CgiHandler::getStdinFd() const
{
	return _stdinFd;
}

int CgiHandler::getStdoutFd() const
{
	return _stdoutFd;
}

/**
 * Escribo un trozo del body pendiente. Solo debo llamar a esto tras
 * recibir POLLOUT del poll() principal sobre getStdinFd().
 */
CgiHandler::StdinWriteResult CgiHandler::writeToStdin()
{
	if (_stdinFd == -1)
		return STDIN_WRITE_HANDLED;

	size_t remaining = _pendingBody.size() - _bodyBytesSent;
	if (remaining == 0)
	{
		closeStdin();
		return STDIN_WRITE_HANDLED;
	}

	ssize_t n = write(_stdinFd, _pendingBody.c_str() + _bodyBytesSent, remaining);
	if (n < 0)
		return STDIN_WRITE_RETRY; // significa “no decido usando errno; vuelvo al bucle y dejo que el siguiente poll() indique si se puede reintentar o si aparece POLLERR”.
	if (n == 0)
		return STDIN_WRITE_FAILED; // write() con cero bytes y body pendiente no hizo ningún progreso, así que se trata como fallo.
	
	_bodyBytesSent += static_cast<size_t>(n);
	if (_bodyBytesSent == _pendingBody.size())
		closeStdin();

	return STDIN_WRITE_HANDLED;
}

/**
 * Leo del pipe de salida. Solo debo llamar a esto tras recibir POLLIN
 * del poll() principal sobre getStdoutFd().
 *
 * La salida esta completa con EOF o, si el script mando Content-Length, al
 * recibir esos bytes. En ambos casos cierro stdout y paso a DONE, aunque el
 * proceso siga vivo: recogerlo es un asunto aparte (ver checkTermination).
 * Si no se puede guardar la salida, cierro stdout sin pasar a DONE y dejo el
 * motivo en getOutputError(): el server responde el error y termina el CGI.
 */
void CgiHandler::readFromStdout()
{
	if (_stdoutFd == -1)
		return;

	char buffer[4096];
	ssize_t n = read(_stdoutFd, buffer, sizeof(buffer));

	if (n < 0)
		return; // Nada listo todavia, reintento en el siguiente POLLIN.
	if (n == 0)
	{
		completeOutput(); // EOF: el script ha cerrado su stdout.
		return;
	}
	if (!storeOutput(buffer, static_cast<size_t>(n)))
		return; // Error al guardar: el motivo queda en _outputError.
	if (_hasContentLength && _bodySize == _expectedBodySize)
		completeOutput(); // Ya tengo todo el body que anuncio el CGI.
}

/**
 * Guardo un bloque leido del CGI. Mientras no acaben las cabeceras todo va a
 * _rawOutput. Despues, el body sigue en memoria hasta MEMORY_BODY_LIMIT y a
 * partir de ahi va a un fichero temporal. Si el CGI mando Content-Length,
 * descarto lo que escriba de mas.
 *
 * @return false si hay que abortar (el motivo queda en _outputError).
 */
bool CgiHandler::storeOutput(const char *data, size_t len)
{
	if (!_headersParsed)
	{
		_rawOutput.append(data, len);
		if (!locateHeaders())
			return true; // Las cabeceras todavia no han terminado.
		if (_hasContentLength && _expectedBodySize > MAX_BODY_SIZE)
			return failOutput(OUTPUT_TOO_LARGE); // No hace falta esperar a recibirlo.
		// Lo que llego junto a las cabeceras ya es body y esta en _rawOutput.
		_bodySize = _rawOutput.size() - _bodyStart;
		if (_hasContentLength && _bodySize > _expectedBodySize)
		{
			_rawOutput.resize(_bodyStart + _expectedBodySize);
			_bodySize = _expectedBodySize;
		}
	}
	else
	{
		if (_hasContentLength && len > _expectedBodySize - _bodySize) // Si lo que voy a guardar supera lo que el CGI anuncio en Content-Length, lo recorto. Esto evita que un CGI malicioso haga crecer indefinidamente la memoria del servidor.
			len = _expectedBodySize - _bodySize; // modifico len para que solo se copie la cantidad de bytes que faltan para completar el body anunciado por Content-Length.
		if (_bodyInFile) // SI ya se esta guardando el body en el file temporal, lo añado ahi directamente. Si falla, el motivo queda en _outputError.
			return writeBodyToFile(data, len);
		_rawOutput.append(data, len); // Si aun no se ha superado MEMORY_BODY_LIMIT, lo guardo en memoria. Si falla, el motivo queda en _outputError.
		_bodySize += len;
	}
	if (!_bodyInFile && _bodySize > MEMORY_BODY_LIMIT) // Si el body supera MEMORY_BODY_LIMIT, lo paso a un fichero temporal y libero la memoria. En _rawOutput solo quedan las cabeceras.
		return spillBodyToFile();
	return true;
}

/**
 * Busco el final de las cabeceras en _rawOutput. Pueden llegar partidas en
 * varias lecturas, asi que sigo desde donde lo deje. Al encontrarlo, anoto
 * donde empieza el body y si el CGI mando un Content-Length valido.
 *
 * Si se acumulan mas de MAX_HEADER_SIZE bytes sin linea en blanco, considero
 * que el script no manda cabeceras y todo es body (igual que hace
 * splitOutput() al llegar a EOF). Asi las cabeceras nunca crecen sin limite.
 *
 * @return true si ya se donde empieza el body.
 */
bool CgiHandler::locateHeaders()
{
	size_t separatorLen;
	if (!findHeaderEnd(_rawOutput, _headerSearchPos, _headerEnd, separatorLen))
	{
		if (_rawOutput.size() <= MAX_HEADER_SIZE) 
		{
			// El separador puede quedar partido entre dos lecturas: la proxima
			// busqueda empieza 3 bytes antes del final ("\r\n\r" + "\n").
			_headerSearchPos = _rawOutput.size() > 3 ? _rawOutput.size() - 3 : 0;
			return false;
		}
		// Si todavia no hay separador y ya es mayor que MAX_HEADER_SIZE, considero que no hay cabeceras y todo es body. Esto evita que un CGI malicioso haga crecer indefinidamente la memoria del servidor.
		_headersParsed = true; 
		_headerless = true; // Todo es body
		_headerEnd = 0;
		_bodyStart = 0;
		return true;
	}
	_headersParsed = true;
	_bodyStart = _headerEnd + separatorLen;

	std::map<std::string, std::string> headers;
	parseHeaders(_rawOutput.substr(0, _headerEnd), headers);
	for (std::map<std::string, std::string>::const_iterator it = headers.begin();
		 it != headers.end(); ++it)
	{
		size_t length = 0;
		if (stringUtils::toLowerString(it->first) == "content-length"
			&& stringUtils::parseSizeT(stringUtils::trim(it->second), length))
		{
			_hasContentLength = true;
			_expectedBodySize = length;
		}
	}
	return true;
}

/**
 * El body ha superado MEMORY_BODY_LIMIT: lo paso a un fichero temporal y
 * libero la memoria. En _rawOutput solo quedan las cabeceras.
 */
bool CgiHandler::spillBodyToFile()
{
	if (!openBodyFile())
		return failOutput(OUTPUT_STORAGE_FAILED);
	bool written = writeAll(_bodyWriteFd, _rawOutput.data() + _bodyStart, _bodySize);
	std::string(_rawOutput, 0, _bodyStart).swap(_rawOutput); // swap: clear()/resize() no liberan la memoria en C++98. Lo que hago es crear una nueva string que solo tiene lascabeceras y hacer un swap con la vieja, que se destruye y libera la memoria. En C++11 y posteriores clear() libera la memoria, pero como el subject exige C++98, uso este truco.
	if (!written)
		return failOutput(OUTPUT_STORAGE_FAILED);
	return true;
}

/**
 * Anado un bloque de body al fichero temporal, respetando MAX_BODY_SIZE.
 * Los ficheros regulares no necesitan pasar por poll() (lo permite el subject).
 */
bool CgiHandler::writeBodyToFile(const char *data, size_t len)
{
	if (len > MAX_BODY_SIZE - _bodySize)
		return failOutput(OUTPUT_TOO_LARGE);
	if (!writeAll(_bodyWriteFd, data, len))
		return failOutput(OUTPUT_STORAGE_FAILED);
	_bodySize += len;
	return true;
}

/**
 * Creo el fichero temporal y lo abro dos veces: una para escribir y otra para
 * leer. Son dos descripciones independientes, asi que la de lectura queda al
 * principio del fichero sin necesitar lseek() (no esta permitido).
 * Borro el nombre en seguida: el contenido sigue accesible mientras haya fds
 * abiertos y el sistema lo libera al cerrar el ultimo, pase lo que pase con
 * el CGI o el cliente. Uso std::remove() porque unlink() no esta permitido.
 */
bool CgiHandler::openBodyFile()
{
	static unsigned long counter = 0;

	for (int attempt = 0; attempt < 100; ++attempt)
	{
		std::ostringstream name;
		name << "/tmp/webserv_cgi_" << time(NULL) << "_" << counter++;
		std::string path = name.str();

		int writeFd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600); // O_EXCL: nunca reutilizo un fichero existente.
		if (writeFd == -1)
			continue; // Probablemente ya existe ese nombre: pruebo con el siguiente.
		int readFd = open(path.c_str(), O_RDONLY);
		std::remove(path.c_str()); // Borro el nombre en cuanto lo abro: el contenido sigue accesible mientras haya fds abiertos y el sistema lo libera al cerrar el ultimo, pase lo que pase con el CGI o el cliente. Esto se da en sistemas POSIX, no en Windows.
		if (readFd == -1
			|| fcntl(writeFd, F_SETFD, FD_CLOEXEC) == -1
			|| fcntl(readFd, F_SETFD, FD_CLOEXEC) == -1) // Que no lo hereden otros CGI.
		{
			close(writeFd);
			if (readFd != -1)
				close(readFd);
			return false;
		}
		_bodyWriteFd = writeFd;
		_bodyReadFd = readFd;
		_bodyInFile = true;
		return true;
	}
	return false;
}

/**
 * Escribo todo el bloque en un fichero regular. write() puede escribir menos
 * de lo pedido; si no avanza, lo trato como error (disco lleno, etc.).
 */
bool CgiHandler::writeAll(int fd, const char *data, size_t len)
{
	while (len > 0)
	{
		ssize_t n = write(fd, data, len);
		if (n <= 0)
			return false;
		data += n;
		len -= static_cast<size_t>(n);
	}
	return true;
}

void CgiHandler::closeBodyFiles()
{
	if (_bodyWriteFd != -1)
	{
		close(_bodyWriteFd);
		_bodyWriteFd = -1;
	}
	if (_bodyReadFd != -1)
	{
		close(_bodyReadFd);
		_bodyReadFd = -1;
	}
}

/**
 * Salida completa: dejo de leer y cierro el extremo de escritura del fichero
 * temporal (el de lectura sigue abierto para el server).
 */
void CgiHandler::completeOutput()
{
	closeStdout();
	if (_bodyWriteFd != -1)
	{
		close(_bodyWriteFd);
		_bodyWriteFd = -1;
	}
	_state = DONE;
}

/**
 * Error al guardar la salida: dejo de leer y libero el fichero temporal.
 * No paso a DONE: el server ve el error, responde y termina el CGI.
 */
bool CgiHandler::failOutput(OutputError error)
{
	_outputError = error;
	closeStdout();
	closeBodyFiles();
	return false;
}

bool CgiHandler::isComplete() const
{
	return _state == DONE;
}

bool CgiHandler::checkTimeout()
{
	if (_state != RUNNING)
		return false;
	if (time(NULL) - _startTime >= TIMEOUT_SECONDS)
	{
		requestTermination();
		_state = TIMED_OUT;
		return true;
	}
	return false;
}

CgiHandler::State CgiHandler::getState() const
{
	return _state;
}

const std::string &CgiHandler::getRawOutput() const
{
	return _rawOutput;
}

CgiHandler::OutputError CgiHandler::getOutputError() const
{
	return _outputError;
}

bool CgiHandler::hasOutput() const
{
	return !_rawOutput.empty() || _bodySize > 0; //_rawOutput solo queda vacia si el CGI no mando cabeceras (_bodyStart == 0) y el body se paso a fichero temporal; en ese caso solo _bodySize indica que hubo salida.
}

/**
 * Separo la salida guardada en cabeceras y body (en memoria). Uso lo que ya
 * se de la lectura (fin de cabeceras, si no las hay...) en lugar de volver a
 * buscar el separador en toda la salida.
 */
void CgiHandler::getOutput(std::map<std::string, std::string> &headers, std::string &body) const
{
	headers.clear();
	body.clear();
	if (!_headersParsed) // EOF sin linea en blanco: no hay cabeceras, todo es body (como splitOutput()).
	{
		body = _rawOutput;
		return;
	}
	if (!_headerless)
		parseHeaders(_rawOutput.substr(0, _headerEnd), headers);
	if (!_bodyInFile)
		body = _rawOutput.substr(_bodyStart);
}

bool CgiHandler::hasBodyFile() const
{
	return _bodyInFile;
}

size_t CgiHandler::getBodySize() const
{
	if (!_headersParsed) // Si no tiene cabeceras, todo es body al llegar a EOF).
		return _rawOutput.size();
	return _bodySize; // Si tiene cabeceras, el body puede estar en memoria o en fichero.
}

int CgiHandler::releaseBodyFd()
{
	int fd = _bodyReadFd;
	_bodyReadFd = -1;
	return fd;
}

/**
 * Mata el CGI sin esperarlo; el server conserva el handler hasta recogerlo.
 * La comprobacion de estado evita mandar la señal mas de una vez.
 */
void CgiHandler::requestTermination()
{
	if (_state == TERMINATING || _state == TIMED_OUT)
		return;

	_state = TERMINATING;
	if (_pid > 0)
		kill(_pid, SIGKILL);
	closeStdin();
	closeStdout();
	closeBodyFiles();
}

/**
 * Intenta recoger al hijo sin bloquear. Si ya se respondio al cliente (DONE)
 * dejo que el script acabe por su cuenta, pero lo mato si agota el timeout.
 *
 * @return true si ya no queda proceso que recoger y se puede borrar el handler.
 */
bool CgiHandler::checkTermination()
{
	if (reapChild())
		return true;
	if (_state == DONE && time(NULL) - _startTime >= TIMEOUT_SECONDS)
		requestTermination(); // Se recogera en una vuelta posterior del loop.
	return false;
}

/**
 * La espera bloqueante queda solo para la destruccion final, nunca para el
 * loop del servidor. Tras SIGKILL el hijo termina enseguida.
 */
void CgiHandler::terminate()
{
	if (_pid > 0)
	{
		kill(_pid, SIGKILL);
		reapChild(true);
	}
	closeStdin();
	closeStdout();
	closeBodyFiles();
}

void CgiHandler::closeStdin()
{
	if (_stdinFd != -1)
	{
		close(_stdinFd);
		_stdinFd = -1;
	}
	std::string().swap(_pendingBody); // Ya no se enviara: libero su memoria (clear() no lo garantiza en C++98).
}

void CgiHandler::closeStdout()
{
	if (_stdoutFd != -1)
	{
		close(_stdoutFd);
		_stdoutFd = -1;
	}
}

/**
 * Recoge al hijo con waitpid(). Con WNOHANG, waitpid devuelve 0 inmediatamente
 * si el hijo sigue vivo; el modo bloqueante se reserva para terminate().
 *
 * @return false si el hijo sigue vivo, true si ya no queda nada que recoger.
 */
bool CgiHandler::reapChild(bool blocking)
{
	if (_pid <= 0)
		return true;

	pid_t result;
	do
	{
		result = waitpid(_pid, NULL, blocking ? 0 : WNOHANG);
	} while (result == -1 && errno == EINTR); // Reintento si una señal interrumpio waitpid.

	if (result == 0)
		return false;
	_pid = -1; // Recogido, o ya no existe un hijo esperable con ese PID.
	return true;
}

/**
 * Construyo las variables de entorno CGI/1.1 a partir de la request.
 * Los headers HTTP normales los traduzco a HTTP_NOMBRE_DE_HEADER, que es
 * el formato estandar que cualquier script CGI espera leer.
 *
 * El cgi_tester oficial exige que PATH_INFO exista y coincida con la ruta
 * de REQUEST_URI (sin la query), por eso PATH_INFO lleva la ruta completa
 * del recurso y no solo el trozo que va despues del script.
 */
std::vector<std::string> CgiHandler::buildEnv(const Request &request) const
{
	std::vector<std::string> env;

	std::string scriptName = request.scriptName.empty() ? request.scriptPath : request.scriptName;
	std::string requestPath = scriptName + request.pathInfo;
	std::string requestUri = requestPath;
	if (!request.queryString.empty())
		requestUri += "?" + request.queryString;

	std::string host;
	for (std::map<std::string, std::string>::const_iterator it = request.headers.begin();
		 it != request.headers.end(); ++it)
	{
		std::string key = it->first;
		for (size_t i = 0; i < key.size(); ++i)
			key[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(key[i])));
		if (key == "host")
			host = it->second;
	}

	std::string serverName = host;
	std::string serverPort = "80";
	size_t colon = host.rfind(':');
	if (colon != std::string::npos)
	{
		size_t bracket = host.rfind(']');
		if (bracket != std::string::npos) // Host IPv6 con puerto: "[::1]:8080".
		{
			if (bracket + 1 < host.size() && host[bracket + 1] == ':')
			{
				serverName = host.substr(0, bracket + 1);
				serverPort = host.substr(bracket + 2);
			}
		}
		else // Host IPv4 o nombre con puerto: "127.0.0.1:8080".
		{
			serverName = host.substr(0, colon);
			serverPort = host.substr(colon + 1);
		}
	}

	env.push_back("GATEWAY_INTERFACE=CGI/1.1");
	env.push_back("SERVER_PROTOCOL=" + (request.serverProtocol.empty() ? std::string("HTTP/1.1")
																		: request.serverProtocol));
	env.push_back("REQUEST_METHOD=" + request.method);
	env.push_back("REQUEST_URI=" + requestUri);
	env.push_back("SCRIPT_NAME=" + scriptName);
	env.push_back("SCRIPT_FILENAME=" + request.scriptPath);
	env.push_back("PATH_INFO=" + requestPath);
	env.push_back("PATH_TRANSLATED=" + request.scriptPath + request.pathInfo);
	env.push_back("QUERY_STRING=" + request.queryString);
	env.push_back("REMOTE_ADDR=" + request.remoteAddr);
	env.push_back("SERVER_NAME=" + serverName);
	env.push_back("SERVER_PORT=" + serverPort);
	env.push_back("SERVER_SOFTWARE=webserv/1.0");

	if (!request.body.empty())
	{
		std::ostringstream lenStream;
		lenStream << request.body.size();
		env.push_back("CONTENT_LENGTH=" + lenStream.str());
	}
	if (!request.contentType.empty())
		env.push_back("CONTENT_TYPE=" + request.contentType);

	for (std::map<std::string, std::string>::const_iterator it = request.headers.begin();
		 it != request.headers.end(); ++it)
	{
		std::string key = "HTTP_" + it->first;
		for (size_t i = 0; i < key.size(); ++i)
		{
			if (key[i] == '-')
				key[i] = '_';
			else
				key[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(key[i])));
		}
		env.push_back(key + "=" + it->second);
	}

	return env;
}

/**
 * Convierto el vector de strings "CLAVE=valor" a un char** terminado en
 * NULL, tal como lo espera execve. Solo lo uso justo antes de execve en
 * el proceso hijo, asi que no hace falta liberar esta memoria: o el
 * proceso reemplaza su imagen, o termina con _exit.
 */
char **CgiHandler::envToArgv(const std::vector<std::string> &env) const
{
	char **argv = new char *[env.size() + 1];
	for (size_t i = 0; i < env.size(); ++i)
		argv[i] = const_cast<char *>(env[i].c_str());
	argv[env.size()] = NULL;
	return argv;
}

/**
 * Busco a partir de "from" el final de las cabeceras: el separador ("\r\n\r\n"
 * o "\n\n") que aparezca primero. El otro podria formar parte del body.
 */
bool CgiHandler::findHeaderEnd(const std::string &raw, size_t from, size_t &headerEnd,
							   size_t &separatorLen)
{
	size_t crlf = raw.find("\r\n\r\n", from);
	size_t lf = raw.find("\n\n", from);

	if (crlf == std::string::npos && lf == std::string::npos)
		return false;
	if (lf == std::string::npos || (crlf != std::string::npos && crlf < lf))
	{
		headerEnd = crlf;
		separatorLen = 4;
	}
	else
	{
		headerEnd = lf;
		separatorLen = 2;
	}
	return true;
}

/**
 * Separo la salida cruda del CGI en headers + body. El formato CGI
 * estandar es: cabeceras tipo "Clave: valor", una linea en blanco, y el
 * body. Si el script no imprime ninguna cabecera, trato todo como body
 * (esto es valido segun el subject).
 */
bool CgiHandler::splitOutput(const std::string &raw, std::map<std::string, std::string> &headers,
							 std::string &body)
{
	size_t headerEnd;
	size_t separatorLen;

	if (!findHeaderEnd(raw, 0, headerEnd, separatorLen))
	{
		body = raw;
		return true;
	}

	parseHeaders(raw.substr(0, headerEnd), headers);
	body = raw.substr(headerEnd + separatorLen);
	return true;
}

/**
 * Convierto el bloque de cabeceras (sin la linea en blanco final) en un mapa.
 * Las lineas sin ':' se ignoran.
 */
void CgiHandler::parseHeaders(const std::string &headerBlock,
							  std::map<std::string, std::string> &headers)
{
	std::istringstream stream(headerBlock);
	std::string line;
	while (std::getline(stream, line))
	{
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);

		size_t colon = line.find(':');
		if (colon == std::string::npos)
			continue;

		std::string key = line.substr(0, colon);
		std::string value = line.substr(colon + 1);
		size_t start = value.find_first_not_of(' ');
		if (start != std::string::npos)
			value = value.substr(start);

		headers[key] = value;
	}
}
