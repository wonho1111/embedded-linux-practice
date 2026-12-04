#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <string.h>

#define MAX_RAND_NUM 4

int main(void)
{
	int n, fd;
	char *input = "12345";
	char output[4096];

	fd = open("/dev/kmsg", O_WRONLY);
	if(fd == -1) {
		printf("kmsg test: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}

	if(write(fd, input, 5) == -1) {
		printf("kmsg test: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}
	
	close(fd);

	
	fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK);
	if(fd == -1) {
		printf("kmsg test: %s (%d)\n", strerror(errno), __LINE__);
		return EXIT_FAILURE;
	}

	for (;;) {
		n = read(fd, output, 4096);
		if(n == -1) {
			printf("kmsg test: %s (%d)\n", strerror(errno), __LINE__);
			return EXIT_FAILURE;
		}
		output[n] = '\0';
		printf("%s", output);
	}

	close(fd);

	return EXIT_SUCCESS;
}
