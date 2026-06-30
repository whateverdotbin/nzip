# What Am I?

Hello stranger. This is yet another compression tool based on DEFLATE compression scheme.
This is not a production compression & performance compressor. Main goal was personal education to understand better how compression is achieved. This project is not about being fast. It's not about saving any single bits. It's about **understanding** how compression in general is achieved.

---
### How to use me?
Repo contains an image and a text file (under **assets** directory).

run ```make img``` to compress the image.

run ```make txt``` to compress the file.

run ```make nzip``` to compile nzip.

Build artifacts are placed inside **build** directory

---
### What do I support?

- [x] Uncompression scheme
- [x] Fixed code scheme with very basic linear search backtracking
- [ ] Dynamic code scheme (TODO)
### TODO
- [ ] Optimisation for the <len, distance> pair
- [ ] Cmd line parser
- [ ] More flexible policy for deciding a block type
---
