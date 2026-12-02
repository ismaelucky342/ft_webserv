/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   HTTPException.hpp                                  :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: mvidal-h <mvidal-h@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/07/09 13:06:19 by mvidal-h          #+#    #+#             */
/*   Updated: 2026/12/02 17:15:04 by mvidal-h         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef HTTPEXCEPTION_HPP
#define HTTPEXCEPTION_HPP

#include <exception>
#include <string>
#include <map>

class HTTPException : public std::exception
{
private:
	int		_statusCode;
	bool	_closeConnection;
	std::map<std::string, std::string> _headers;

public:
	HTTPException(int statusCode, bool closeConnection);
	HTTPException(const HTTPException &other);
	HTTPException &operator=(const HTTPException &other);
	virtual ~HTTPException() throw();

	int getStatusCode() const;
	bool getCloseConnection() const;
	const std::map<std::string, std::string> &getHeaders() const;
	
	void addHeader(const std::string &key, const std::string &value);
};

#endif