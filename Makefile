AD := assets
BD := build
ID := include 
CC := gcc
files := CRC32.c sw.c nzip.c

nzip: $(files)
	$(CC) -o $(BD)/$@ -I$(ID) $^

img: $(AD)/IMAGE.jpg nzip
	$(BD)/nzip $(BD)/image.gz < $<

txt: $(AD)/file.txt nzip
	$(BD)/nzip $(BD)/file.gz < $<

clean: 
	rm -r $(BD)/*
.PHONY: clean
