# make -C tests : build + chay test codec tren PC, kiem tra 2 ban codec giong nhau
test: test_codec
	cmp ../client/mesh_codec.c ../server/mesh_codec.c
	cmp ../client/mesh_codec.h ../server/mesh_codec.h
	cmp ../client/my_model_def.h ../server/my_model_def.h
	./test_codec
test_codec: test_codec.c ../client/mesh_codec.c ../client/mesh_codec.h
	$(CC) -std=c99 -Wall -Wextra -Werror -O2 -o $@ test_codec.c ../client/mesh_codec.c
clean:
	rm -f test_codec
