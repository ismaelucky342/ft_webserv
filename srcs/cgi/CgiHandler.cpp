/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   CgiHandler.cpp                                     :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 18:32:19 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 18:32:37 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#include "cgi/CgiHandler.hpp"
#include "stringUtils.hpp"
#include "headerUtils.hpp"

#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <cerrno>
#include <sstream>
#include <cctype>
#include <cstdlib>

CgiHandler::CgiHandler()
	: _state(NOT_STARTED), _pid(-1), _stdinFd(-1), _stdoutFd(-1), _bodyBytesSent(0),
	  _headerSearchPos(0), _headersParsed(false), _hasContentLength(false),
	  _expectedOutputSize(0), _outputError(OUTPUT_OK), _startTime(0)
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
bool CgiHandler::start(Request &request, const std::string &interpreterPath)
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
bool CgiHandler::setupParent(pid_t childPid, int inPipe[2], int outPipe[2], Request &request)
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

	_pendingBody.swap(request.body); // Me quedo con el body sin copiarlo: request.body queda vacio.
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
 *
 * Si las cabeceras no son validas tambien dejo de leer: el motivo queda en
 * getOutputError() y el server responde el error y termina el CGI.
 */
void CgiHandler::readFromStdout()
{
	if (_stdoutFd == -1)
		return;

	char buffer[4096];
	ssize_t n = read(_stdoutFd, buffer, sizeof(buffer));

	if (n < 0)
		return; // Nada listo todavia, reintento en el siguiente POLLIN.
	if (n > 0)
	{
		_rawOutput.append(buffer, static_cast<size_t>(n));
		if (!hasFullContentLength() && _outputError == OUTPUT_OK)
			return;
	}
	closeStdout();
	_state = DONE;
}

/**
 * Compruebo si ya tengo las cabeceras y todos los bytes de body que anuncio
 * el CGI. Las cabeceras pueden llegar partidas en varias lecturas, y las
 * analizo una sola vez. Sin un Content-Length valido devuelvo siempre false:
 * entonces el final lo marca EOF. Si el script escribe de mas, lo descarto.
 * Si las cabeceras no son validas, lo anoto en _outputError.
 */
bool CgiHandler::hasFullContentLength()
{
	if (!_headersParsed)
	{
		size_t headerEnd;
		size_t separatorLen;
		if (!findHeaderEnd(_rawOutput, _headerSearchPos, headerEnd, separatorLen))
		{
			// El separador puede quedar partido entre dos lecturas: la proxima
			// busqueda empieza 3 bytes antes del final ("\r\n\r" + "\n").
			_headerSearchPos = _rawOutput.size() > 3 ? _rawOutput.size() - 3 : 0;
			return false;
		}
		_headersParsed = true;

		size_t bodyStart = headerEnd + separatorLen;
		// Valido las cabeceras en cuanto las tengo: si estan mal no tiene sentido
		// seguir leyendo, y asi el error llega enseguida aunque el CGI siga vivo.
		HeaderList headers;
		if (!parseHeaders(_rawOutput.substr(0, headerEnd), headers) || !hasConsistentCgiFields(headers))
		{
			_outputError = OUTPUT_INVALID_HEADERS;
			return false;
		}
		for (HeaderList::const_iterator it = headers.begin(); it != headers.end(); ++it)
		{
			size_t length = 0;
			if (stringUtils::toLowerString(it->first) == "content-length"
				&& stringUtils::parseSizeT(it->second, length) // Un Content-Length no numerico se ignora y el final lo marca EOF.
				&& length <= static_cast<size_t>(-1) - bodyStart) // La suma de abajo no debe desbordar.
			{
				_hasContentLength = true;
				_expectedOutputSize = bodyStart + length;
			}
		}
	}
	if (!_hasContentLength || _rawOutput.size() < _expectedOutputSize)
		return false;
	_rawOutput.resize(_expectedOutputSize);
	return true;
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

CgiHandler::OutputError CgiHandler::getOutputError() const
{
	return _outputError;
}

const std::string &CgiHandler::getRawOutput() const
{
	return _rawOutput;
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
 * request contiene las cabeceras a reenviar y el ID de sesión validado.
 * Devuelve las variables que se entregarán al intérprete.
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
	if (!request.sessionId.empty())
		env.push_back("WEBSERV_SESSION_ID=" + request.sessionId);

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
bool CgiHandler::splitOutput(const std::string &raw, HeaderList &headers, std::string &body)
{
	size_t headerEnd;
	size_t separatorLen;

	if (!findHeaderEnd(raw, 0, headerEnd, separatorLen))
	{
		body = raw;
		return true;
	}

	body = raw.substr(headerEnd + separatorLen);
	return parseHeaders(raw.substr(0, headerEnd), headers);
}

/**
 * Convierto el bloque de cabeceras (sin la linea en blanco final) en una lista,
 * conservando el orden y las repetidas. Cada linea se valida con las mismas
 * reglas que las cabeceras de una peticion (headerUtils::parseHeaderLine):
 * nombre valido, sin obs-fold, con ':' y sin caracteres de control en el valor.
 *
 * @return false en cuanto una linea no es una cabecera valida. En ese caso el
 *         contenido de headers esta incompleto y no debe usarse.
 */
bool CgiHandler::parseHeaders(const std::string &headerBlock, HeaderList &headers)
{
	std::istringstream stream(headerBlock);
	std::string line;
	std::string key;
	std::string value;

	while (std::getline(stream, line))
	{
		if (!line.empty() && line[line.size() - 1] == '\r')
			line.erase(line.size() - 1);
		if (!headerUtils::parseHeaderLine(line, key, value))
			return false;
		headers.push_back(std::make_pair(key, value));
	}
	return true;
}

/**
 * Los campos propios de CGI (Content-Type, Location, Status, RFC 3875) y
 * Content-Length no pueden aparecer con valores distintos: no sabriamos cual
 * usar. Si se repiten con el mismo valor no pasa nada. El resto de cabeceras
 * si pueden repetirse (Set-Cookie, Cache-Control...).
 */
bool CgiHandler::hasConsistentCgiFields(const HeaderList &headers)
{
	const char *singleFields[] = {"content-type", "content-length", "location", "status"};
	const size_t singleCount = sizeof(singleFields) / sizeof(singleFields[0]);

	for (size_t i = 0; i < headers.size(); ++i)
	{
		std::string key = stringUtils::toLowerString(headers[i].first);
		bool isSingle = false;
		for (size_t f = 0; f < singleCount; ++f)
			if (key == singleFields[f])
				isSingle = true;
		if (!isSingle)
			continue;
		for (size_t j = i + 1; j < headers.size(); ++j)
		{
			if (stringUtils::toLowerString(headers[j].first) == key
				&& headers[j].second != headers[i].second)
				return false;
		}
	}
	return true;
}
