#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <ctype.h>

// Limpa resto do stdin (para evitar problemas ao ler char depois de int)
void clear_stdin() {
    int c;
    while ((c = getchar()) != '\n' && c != EOF) { }
}

int main() {
    int segredo, palpite;
    int tentativas, max_tentativas;
    int nivel;
    char jogar_novamente;

    srand((unsigned) time(NULL));

    printf("=== Jogo: Adivinhe o Número ===\n\n");
    do {
        // Escolha de nível
        printf("Escolha o nível:\n");
        printf("  1) Fácil   (15 tentativas)\n");
        printf("  2) Médio   (10 tentativas)\n");
        printf("  3) Difícil (5 tentativas)\n");
        printf("Digite 1, 2 ou 3: ");
        if (scanf(\"%d\", &nivel) != 1) {
            clear_stdin();
            printf("Entrada inválida. Usando nível Médio.\n");
            nivel = 2;
        }
        clear_stdin();

        if (nivel == 1) max_tentativas = 15;
        else if (nivel == 3) max_tentativas = 5;
        else max_tentativas = 10;

        // Gera número secreto de 1 a 100
        segredo = rand() % 100 + 1;
        tentativas = 0;

        printf("\nOk! Pensei em um número entre 1 e 100.\n");
        printf("Você tem %d tentativas. Boa sorte!\n\n", max_tentativas);

        int ganhou = 0;
        while (tentativas < max_tentativas) {
            tentativas++;
            printf("Tentativa %d/%d - Seu palpite: ", tentativas, max_tentativas);

            if (scanf(\"%d\", &palpite) != 1) {
                clear_stdin();
                printf("Entrada inválida. Esta tentativa será perdida.\n\n");
                continue;
            }
            clear_stdin();

            if (palpite < 1 || palpite > 100) {
                printf("Por favor, digite um número entre 1 e 100.\n\n");
                continue;
            }

            if (palpite == segredo) {
                printf("🎉 Parabéns! Você acertou o número %d em %d tentativa(s).\n\n", segredo, tentativas);
                ganhou = 1;
                break;
            } else if (palpite < segredo) {
                printf("Maior! Tente um número maior.\n\n");
            } else {
                printf("Menor! Tente um número menor.\n\n");
            }
        }

        if (!ganhou) {
            printf("😕 Suas tentativas acabaram. O número era %d.\n\n", segredo);
        }

        // Pergunta para jogar novamente
        printf("Deseja jogar novamente? (s/n): ");
        jogar_novamente = getchar();
        clear_stdin();
        // aceita 'S' ou 's' como sim
        jogar_novamente = (char) tolower((unsigned char) jogar_novamente);
        printf("\n");
    } while (jogar_novamente == 's');

    printf("Obrigado por jogar! Até a próxima.\n");
    return 0;
}
