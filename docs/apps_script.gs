// =====================================================================
//  Apps Script da separadora de tampas (colar em script.google.com)
//
//  O ESP32 grava no Firebase:
//    /configuracao/email_destino  -> "quem@recebe.com"  (troque aqui ou pela página do ESP)
//    /sessoes/<código>            -> {"email":"...","tempo_s":600,"metal":3,"peso_metal_g":6.9,
//                                     "descartadas":2,"peso_descartadas_g":4.4,
//                                         "cores":[{"nome":"Branca","n":10,"peso_g":22.0},...],
//                                     "hora":1764400000000}
//
//  Este script manda três tipos de e-mail:
//    - NA HORA: o ESP chama este script (gatilho) logo depois de gravar uma
//      sessão. O e-mail traz a sessão e o total do mês até agora.
//    - SEMANAL: toda segunda-feira às 7 h (últimos 7 dias).
//    - MENSAL : todo dia 1º às 7 h (o mês anterior inteiro).
//
//  Como instalar (uma vez só):
//    1. script.google.com > Novo projeto > apague tudo, cole este arquivo > Salvar.
//    2. Preencha FIREBASE_URL e SEGREDO abaixo (iguais ao config.h).
//    3. Escolha a função criarGatilhos e clique em Executar (autorize o acesso).
//       Isso liga o relatório semanal e o mensal.
//    4. Implantar > Nova implantação > tipo "App da Web":
//         Executar como: Eu      Quem pode acessar: Qualquer pessoa
//       Copie o endereço que termina em /exec e cole no GATILHO_APPS_SCRIPT_URL
//       do config.h. Grave o ESP de novo.
//    Testar sem o ESP: execute a função testarEmail.
//    ATENÇÃO: se mudar este código, faça Implantar > Gerenciar implantações >
//    editar (lápis) > Versão: "Nova versão", senão o endereço /exec usa o código antigo.
// =====================================================================

const FIREBASE_URL = 'https://dbtcc-e8f3f-default-rtdb.firebaseio.com'; // igual ao config.h
const SEGREDO = '';                 // igual ao FIREBASE_SEGREDO do config.h
const CHAVE_GATILHO = 'tcc-tampas-2026'; // igual ao GATILHO_CHAVE do config.h
const DESTINO_PADRAO = '';          // e-mail usado se o banco não tiver nenhum

// ---------------------------------------------------------------------
//  1) GATILHO: o ESP abre .../exec?acao=relatorio&chave=...&sessao=<código>
// ---------------------------------------------------------------------
function doGet(e) {
  const p = e.parameter || {};
  if (p.chave !== CHAVE_GATILHO) {
    return ContentService.createTextOutput('chave errada'); // alguém de fora tentando disparar
  }
  if (p.acao === 'relatorio') {
    const enviou = relatorioDaSessao(p.sessao);
    return ContentService.createTextOutput(enviou ? 'ok' : 'sem destino');
  }
  return ContentService.createTextOutput('acao desconhecida');
}

// E-mail da sessão que acabou de chegar + total do mês até agora
function relatorioDaSessao(codigoSessao) {
  const destino = emailDestino();
  if (!destino) {
    Logger.log('Sem e-mail de destino no banco: nada enviado');
    return false;
  }
  const agora = new Date();
  const inicioDoMes = new Date(agora.getFullYear(), agora.getMonth(), 1);
  const sessao = codigoSessao ? lerFirebase('/sessoes/' + codigoSessao) : null;

  let html = '<h2>Relatório da separadora de tampas</h2>';
  if (sessao) {
    html += '<h3>Esta sessão (' + dataHora(new Date(sessao.hora)) + ')</h3>' + tabela(somar([sessao]));
  }
  html += '<h3>Total do mês até agora</h3>' + tabela(somarPeriodo(inicioDoMes, new Date(agora.getTime() + 60000)));
  html += rodape();
  MailApp.sendEmail({ to: destino, subject: 'Relatório da separadora de tampas', htmlBody: html });
  Logger.log('Relatório da sessão enviado para ' + destino);
  return true;
}

// ---------------------------------------------------------------------
//  2) RELATÓRIOS AUTOMÁTICOS (chamados pelos gatilhos de horário)
// ---------------------------------------------------------------------
function relatorioSemanal() {
  const fim = new Date();
  const inicio = new Date(fim.getTime() - 7 * 24 * 60 * 60 * 1000);
  relatorioDoPeriodo('Relatório semanal', inicio, fim);
}

function relatorioMensal() {
  const hoje = new Date();
  const inicio = new Date(hoje.getFullYear(), hoje.getMonth() - 1, 1); // dia 1 do mês passado
  const fim = new Date(hoje.getFullYear(), hoje.getMonth(), 1);        // dia 1 deste mês
  relatorioDoPeriodo('Relatório mensal', inicio, fim);
}

function relatorioDoPeriodo(titulo, inicio, fim) {
  const destino = emailDestino();
  if (!destino) {
    Logger.log('Sem e-mail de destino no banco: nada enviado');
    return;
  }
  const periodo = data(inicio) + ' a ' + data(new Date(fim.getTime() - 1));
  const html = '<h2>' + titulo + ' da separadora de tampas</h2><p>Período: ' + periodo + '</p>' +
               tabela(somarPeriodo(inicio, fim)) + rodape();
  MailApp.sendEmail({ to: destino, subject: titulo + ' - separadora de tampas', htmlBody: html });
  Logger.log(titulo + ' enviado para ' + destino);
}

// Executar UMA vez: apaga os gatilhos antigos e cria o semanal e o mensal
function criarGatilhos() {
  ScriptApp.getProjectTriggers().forEach(function (g) { ScriptApp.deleteTrigger(g); });
  ScriptApp.newTrigger('relatorioSemanal').timeBased().onWeekDay(ScriptApp.WeekDay.MONDAY).atHour(7).create();
  ScriptApp.newTrigger('relatorioMensal').timeBased().onMonthDay(1).atHour(7).create();
}

// Teste manual: manda o relatório do mês para o e-mail do banco
function testarEmail() {
  relatorioDaSessao('');
}

// ---------------------------------------------------------------------
//  3) LEITURA E SOMA DOS DADOS
// ---------------------------------------------------------------------
function lerFirebase(caminho) {
  const endereco = FIREBASE_URL + caminho + '.json' + (SEGREDO ? '?auth=' + SEGREDO : '');
  return JSON.parse(UrlFetchApp.fetch(endereco).getContentText());
}

function emailDestino() {
  return lerFirebase('/configuracao/email_destino') || DESTINO_PADRAO;
}

// Soma todas as sessões com inicio <= hora < fim
function somarPeriodo(inicio, fim) {
  const todas = lerFirebase('/sessoes') || {};
  const doPeriodo = [];
  for (const codigo in todas) {
    const s = todas[codigo];
    if (s.hora && s.hora >= inicio.getTime() && s.hora < fim.getTime()) {
      doPeriodo.push(s);
    }
  }
  return somar(doPeriodo);
}

// Junta uma lista de sessões num total só
function somar(sessoes) {
  const t = { sessoes: 0, tempo_s: 0, metal: 0, peso_metal_g: 0, descartadas: 0, peso_descartadas_g: 0, cores: {} };
  sessoes.forEach(function (s) {
    t.sessoes++;
    t.tempo_s += s.tempo_s || 0;
    t.metal += s.metal || 0;
    t.peso_metal_g += s.peso_metal_g || 0;
    t.descartadas += s.descartadas || 0;
    t.peso_descartadas_g += s.peso_descartadas_g || 0;
    (s.cores || []).forEach(function (c) {
      if (!t.cores[c.nome]) { t.cores[c.nome] = { n: 0, peso_g: 0 }; }
      t.cores[c.nome].n += c.n || 0;
      t.cores[c.nome].peso_g += c.peso_g || 0;
    });
  });
  return t;
}

// ---------------------------------------------------------------------
//  4) MONTAGEM DO E-MAIL
// ---------------------------------------------------------------------
function tabela(t) {
  let total = t.metal + t.descartadas;
  let pesoTotal = t.peso_metal_g + t.peso_descartadas_g;
  for (const nome in t.cores) {
    total += t.cores[nome].n;
    pesoTotal += t.cores[nome].peso_g;
  }
  const reconhecidas = total - t.descartadas;           // separadas num destino certo
  const vazao = t.tempo_s ? total / (t.tempo_s / 60) : 0; // tampas por minuto

  let linhas = '';
  for (const nome in t.cores) {
    linhas += linha(nome, t.cores[nome].n, total, t.cores[nome].peso_g);
  }
  linhas += linha('Metal', t.metal, total, t.peso_metal_g);
  linhas += linha('Descartadas', t.descartadas, total, t.peso_descartadas_g);
  linhas += '<tr style="font-weight:bold"><td>Total</td><td>' + total + '</td><td>100 %</td><td>' +
            peso(pesoTotal) + '</td></tr>';

  return '<table border="1" cellpadding="6" style="border-collapse:collapse">' +
         '<tr style="background:#eee"><th>Destino</th><th>Quantidade</th><th>%</th><th>Peso</th></tr>' +
         linhas + '</table>' +
         '<p><b>Reconhecidas:</b> ' + reconhecidas + ' de ' + total + ' (' + pct(reconhecidas, total) + ')<br>' +
         '<b>Vazão média:</b> ' + vazao.toFixed(1) + ' tampas/min<br>' +
         '<b>Tempo de operação:</b> ' + (t.tempo_s / 60).toFixed(1) + ' min (' + t.sessoes + ' sessões)</p>';
}

function rodape() {
  return '<p style="color:#777">Peso calculado: quantidade x peso médio de uma tampa (config.h do ESP32).</p>';
}

function linha(nome, n, total, gramas) {
  return '<tr><td>' + nome + '</td><td>' + n + '</td><td>' + pct(n, total) + '</td><td>' + peso(gramas) + '</td></tr>';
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

function dataHora(d) {
  return Utilities.formatDate(d, 'America/Sao_Paulo', 'dd/MM/yyyy HH:mm');
}
