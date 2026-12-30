/* ************************************************************************** */
/*                                                                            */
/*                                                        :::      ::::::::   */
/*   SessionIdGenerator.hpp                             :+:      :+:    :+:   */
/*                                                    +:+ +:+         +:+     */
/*   By: ide-dieg <ide-dieg@student.42madrid.com    +#+  +:+       +#+        */
/*                                                +#+#+#+#+#+   +#+           */
/*   Created: 2026/12/30 17:39:34 by ide-dieg          #+#    #+#             */
/*   Updated: 2026/12/30 17:39:36 by ide-dieg         ###   ########.fr       */
/*                                                                            */
/* ************************************************************************** */

#ifndef SESSION_ID_GENERATOR_HPP
#define SESSION_ID_GENERATOR_HPP

#include <string>

class SessionIdGenerator
{
public:
	enum { ID_BYTES = 32, ID_LENGTH = ID_BYTES * 2 };

	SessionIdGenerator();
	~SessionIdGenerator();
	bool openSource();
	void closeSource();
	int getFd() const;
	bool hasId() const;
	bool refill();
	std::string takeId();

private:
	int _fd;
	unsigned char _buffer[4096];
	size_t _offset;
	size_t _end;

	SessionIdGenerator(const SessionIdGenerator &other);
	SessionIdGenerator &operator=(const SessionIdGenerator &other);
};

#endif
