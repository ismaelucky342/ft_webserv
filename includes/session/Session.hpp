#ifndef SESSION_HPP
#define SESSION_HPP

#include <ctime>
#include <string>

class Session
{
public:
	Session(const std::string &id, std::time_t now);

	const std::string &getId() const;
	std::time_t getCreatedAt() const;
	std::time_t getLastActivity() const;
	void touch(std::time_t now);
	bool isExpired(std::time_t now, double idleSeconds) const;

private:
	std::string _id;
	std::time_t _createdAt;
	std::time_t _lastActivity;
};

#endif
