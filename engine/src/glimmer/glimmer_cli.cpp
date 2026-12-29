// The standalone program and the unified --family entry share one implementation.
int strata_glimmer_serve(int argc, char** argv);
int main(int argc, char** argv) {
    return strata_glimmer_serve(argc, argv);
}
