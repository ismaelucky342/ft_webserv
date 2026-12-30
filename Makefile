NAME		=	webserv

CC			=	c++
CPPFLAGS	=	-Wall -Werror -Wextra -std=c++98 #-g -fsanitize=address

# directories
SRC_DIR		=	srcs/
OBJ_DIR		=	objs/
INC_DIR		=	includes/

# controll codes
RESET		=	\033[0m
GREEN		=	\033[32m
YELLOW		=	\033[33m
BLUE		=	\033[34m
RED			=	\033[31m
UP			=	\033[A
CUT			=	\033[K

#source files
SRC_FILES	=	main.cpp \
				stringUtils.cpp \
				headerUtils.cpp \
				networkUtils.cpp \
				pathUtils.cpp \
				signals.cpp \
				server/Server.cpp \
				server/ServerPost.cpp \
				server/ServerSession.cpp \
				server/ServerSocket.cpp \
				server/Client.cpp \
				session/Session.cpp \
				session/SessionManager.cpp \
				session/SessionIdGenerator.cpp \
				session/cookieUtils.cpp \
				config/BlockParser.cpp \
				config/Config.cpp \
				config/ConfigParser.cpp \
				config/Directives.cpp \
				config/Listen.cpp \
				config/Location.cpp \
				config/LocationParser.cpp \
				config/ServerParser.cpp \
				config/Token.cpp \
				config/Tokenizer.cpp \
				http/Autoindex.cpp \
				http/HTTPException.cpp \
				http/HTTPRequest.cpp \
				http/HTTPRequestParser.cpp \
				http/HTTPResponse.cpp \
				http/HTTPStatus.cpp \
				http/HTTPMethods.cpp \
				cgi/CgiHandler.cpp \

OBJ_FILES	=	$(SRC_FILES:.cpp=.o)

#paths
SRC			=	$(addprefix $(SRC_DIR), $(SRC_FILES))
OBJ			=	$(addprefix $(OBJ_DIR), $(OBJ_FILES))

#all rule
all: $(NAME)

#compile the executable
$(NAME): $(OBJ)
	@echo -e "$(YELLOW)Compiling [$(NAME)]...$(RESET)"
	@$(CC) $(CPPFLAGS) $(OBJ) -o $(NAME)
	@echo -e "$(GREEN)Finished [$(NAME)]$(RESET)"

#compile objects
$(OBJ_DIR)%.o: $(SRC_DIR)%.cpp Makefile
	@mkdir -p $(dir $@)
	@echo -e "$(YELLOW)Compiling [$@]...$(RESET)"
	@$(CC) $(CPPFLAGS) -MMD -MP -I $(INC_DIR) -o $@ -c $<
	@printf "$(UP)$(CUT)"
	@echo -e "$(GREEN)Finished [$@]$(RESET)"
	@printf "$(UP)$(CUT)"

-include $(OBJ:.o=.d)

#clean rule
clean:
	@if [ -d "$(OBJ_DIR)" ]; then \
	rm -rf $(OBJ_DIR); \
	echo -e "$(BLUE)Deleting all objects $(RESET)"; else \
	echo "No objects to remove."; \
	fi;

#fclean rule
fclean: clean
	@if [ -f "$(NAME)" ]; then \
	rm -f $(NAME); \
	echo -e "$(BLUE)Deleting $(NAME) $(RESET)"; else \
	echo "No Executable to remove."; \
	fi;

#re rule
re: fclean all

PYTHON		?=	python3

# tester e2e: mezcla tester oficial + CGI + hoja de evaluacion.
# Arranca su propio webserv con una configuracion temporal y lo para al terminar.
test: $(NAME) test-session
	@$(PYTHON) tests/e2e/run.py

# Pruebas unitarias de caducidad, cookies y generación de IDs.
TEST_SESSION_OBJ = $(OBJ_DIR)tests/test_session.o
TEST_SESSION_BIN = $(OBJ_DIR)tests/test_session.out

$(TEST_SESSION_OBJ): tests/session/test_session.cpp Makefile
	@mkdir -p $(dir $@)
	@$(CC) $(CPPFLAGS) -MMD -MP -I $(INC_DIR) -o $@ -c $<

-include $(TEST_SESSION_OBJ:.o=.d)

$(TEST_SESSION_BIN): $(TEST_SESSION_OBJ) $(filter $(OBJ_DIR)session/%,$(OBJ)) $(OBJ_DIR)stringUtils.o
	@$(CC) $(CPPFLAGS) $^ -o $@

test-session: $(TEST_SESSION_BIN)
	@./$(TEST_SESSION_BIN)

#cgi standalone test (no depende de $(OBJ) ni toca objs/, para no interferir
#con el resto del build mientras el CGI no esta integrado en el server)
TEST_CGI_BIN	=	test_cgi

test-cgi:
	@echo -e "$(YELLOW)Compiling [$(TEST_CGI_BIN)]...$(RESET)"
	@$(CC) $(CPPFLAGS) -I $(INC_DIR) -I $(INC_DIR)cgi \
		$(SRC_DIR)cgi/CgiHandler.cpp $(SRC_DIR)stringUtils.cpp $(SRC_DIR)headerUtils.cpp tests/cgi/test_cgi.cpp \
		-o $(TEST_CGI_BIN)
	@echo -e "$(GREEN)Finished [$(TEST_CGI_BIN)]$(RESET)"
	@./$(TEST_CGI_BIN)

clean-test-cgi:
	@rm -f $(TEST_CGI_BIN)

#phony
.PHONY: all clean fclean re test test-session test-cgi clean-test-cgi
