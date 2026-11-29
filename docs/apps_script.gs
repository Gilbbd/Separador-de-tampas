// =====================================================================
//  Apps Script da separadora de tampas (colar em script.google.com)
//
//  O ESP32 grava cada SESSÃO de separação no Firebase em /sessoes:
//    {"email":"...","tempo_s":600,"metal":3,"peso_metal_g":7.5,
//     "descartadas":2,"peso_descartadas_g":5.0,
//     "cores":[{"nome":"Branca","n":10,"peso_g":25.0},...],"hora":1764400000000}
//
//  Este script soma as sessões do período e manda dois relatórios:
//    - SEMANAL: toda segunda-feira às 7 h (últimos 7 dias);
//    - MENSAL : todo dia 1º às 7 h (o mês anterior inteiro).
//
//  Como usar (uma vez só):
//    1. script.google.com > Novo projeto > cole este arquivo > Salvar.
//    2. Escolha a função criarGatilhos e clique em Executar.
//    3. Autorize o acesso (e-mail e conexão externa).
//  Para testar na hora: execute relatorioSemanal.
// =====================================================================

const FIREBASE_URL = 'https://dbtcc-e8f3f-default-rtdb.firebaseio.com'; // igual ao config.h
const SEGREDO = '';        // igual ao FIREBASE_SEGREDO do config.h (vazio = regras abertas)
const DESTINO_PADRAO = ''; // e-mail usado se no período não houver sessão com e-mail

// ---------------------------------------------------------------------
//  1) Os dois relatórios (chamados pelos gatilhos)
// ---------------------------------------------------------------------
function relatorioSemanal() {
  const fim = new Date();
  const inicio = new Date(fim.getTime() - 7 * 24 * 60 * 60 * 1000);
  enviarRelatorio('Relatório semanal', inicio, fim);
}

function relatorioMensal() {
  const hoje = new Date();
  const inicio = new Date(hoje.getFullYear(), hoje.getMonth() - 1, 1); // dia 1 do mês passado
  const fim = new Date(hoje.getFullYear(), hoje.getMonth(), 1);        // dia 1 deste mês
  enviarRelatorio('Relatório mensal', inicio, fim);
}

// Executar UMA vez: apaga gatilhos antigos e cria o semanal e o mensal
function criarGatilhos() {
  ScriptApp.getProjectTriggers().forEach(function (g) { ScriptApp.deleteTrigger(g); });
  ScriptApp.newTrigger('relatorioSemanal').timeBased()
    .onWeekDay(ScriptApp.WeekDay.MONDAY).atHour(7).create();
  ScriptApp.newTrigger('relatorioMensal').timeBased()
    .onMonthDay(1).atHour(7).create();
}

// ---------------------------------------------------------------------
//  2) Soma as sessões do período (inicio <= hora < fim)
// ---------------------------------------------------------------------
function somarSessoes(inicio, fim) {
  const resposta = UrlFetchApp.fetch(endereco('/sessoes'));
  const sessoes = JSON.parse(resposta.getContentText()) || {};
  const s = { sessoes: 0, tempo_s: 0, metal: 0, peso_metal_g: 0,
              descartadas: 0, peso_descartadas_g: 0, cores: {}, email: '', ultima: 0 };

  for (const id in sessoes) {
    const x = sessoes[id];
    if (!x.hora || x.hora < inicio.getTime() || x.hora >= fim.getTime()) {
      continue; // fora do período
    }
    s.sessoes++;
    s.tempo_s += x.tempo_s || 0;
    s.metal += x.metal || 0;
    s.peso_metal_g += x.peso_metal_g || 0;
    s.descartadas += x.descartadas || 0;
    s.peso_descartadas_g += x.peso_descartadas_g || 0;
    (x.cores || []).forEach(function (c) {
      if (!s.cores[c.nome]) {
        s.cores[c.nome] = { n: 0, peso_g: 0 };
      }
      s.cores[c.nome].n += c.n || 0;
      s.cores[c.nome].peso_g += c.peso_g || 0;
    });
    if (x.email && x.hora > s.ultima) { // o e-mail da sessão mais recente
      s.ultima = x.hora;
      s.email = x.email;
    }
  }
  return s;
}

// ---------------------------------------------------------------------
//  3) Monta a tabela e manda o e-mail
// ---------------------------------------------------------------------
function enviarRelatorio(titulo, inicio, fim) {
  const s = somarSessoes(inicio, fim);
  const destino = s.email || DESTINO_PADRAO;
  if (!destino) {
    Logger.log('Sem e-mail de destino: nada enviado');
    return;
  }

  let total = s.metal + s.descartadas;
  for (const nome in s.cores) {
    total += s.cores[nome].n;
  }
  const pesoTotal = Object.keys(s.cores).reduce(function (soma, nome) {
    return soma + s.cores[nome].peso_g;
  }, s.peso_metal_g + s.peso_descartadas_g);
  const acertadas = total - s.descartadas; // reconhecidas e separadas num destino
  const vazao = s.tempo_s ? total / (s.tempo_s / 60) : 0; // tampas por minuto

  let linhas = '';
  for (const nome in s.cores) {
    linhas += linha(nome, s.cores[nome].n, total, s.cores[nome].peso_g);
  }
  linhas += linha('Metal', s.metal, total, s.peso_metal_g);
  linhas += linha('Descartadas', s.descartadas, total, s.peso_descartadas_g);
  linhas += '<tr style="font-weight:bold"><td>Total</td><td>' + total + '</td><td>100 %</td><td>' +
            peso(pesoTotal) + '</td></tr>';

  const periodo = data(inicio) + ' a ' + data(new Date(fim.getTime() - 1));
  const html =
    '<h2>' + titulo + ' da separadora de tampas</h2>' +
    '<p>Período: ' + periodo + ' (' + s.sessoes + ' sessões)</p>' +
    '<table border="1" cellpadding="6" style="border-collapse:collapse">' +
    '<tr style="background:#eee"><th>Destino</th><th>Quantidade</th><th>%</th><th>Peso</th></tr>' +
    linhas + '</table>' +
    '<p><b>Acertadas</b> (reconhecidas pela máquina): ' + acertadas + ' de ' + total +
    ' (' + pct(acertadas, total) + ')<br>' +
    '<b>Vazão média:</b> ' + vazao.toFixed(1) + ' tampas/min<br>' +
    '<b>Tempo de operação:</b> ' + (s.tempo_s / 60).toFixed(0) + ' min</p>' +
    '<p style="color:#777">Peso calculado: quantidade x peso médio de uma tampa (config.h).</p>';

  MailApp.sendEmail({ to: destino, subject: titulo + ' - separadora de tampas', htmlBody: html });
  Logger.log(titulo + ' enviado para ' + destino);
}

// ---------------------------------------------------------------------
//  4) Ajudantes
// ---------------------------------------------------------------------
// Endereço REST do Firebase: caminho + ".json" (+ segredo, se houver)
function endereco(caminho) {
  return FIREBASE_URL + caminho + '.json' + (SEGREDO ? '?auth=' + SEGREDO : '');
}

function linha(nome, n, total, gramas) {
  return '<tr><td>' + nome + '</td><td>' + n + '</td><td>' + pct(n, total) + '</td><td>' +
         peso(gramas) + '</td></tr>';
}

function pct(n, total) {
  return (total ? (100 * n / total).toFixed(1) : '0.0') + ' %';
}

function peso(gramas) {
  return gramas >= 1000 ? (gramas / 1000).toFixed(2) + ' kg' : gramas.toFixed(1) + ' g';
}

function data(d) {
  return Utilities.formatDate(d, 'America/Sao_Paulo', 'dd/MM/yyyy');
}
