import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import EditIcon from 'react-icons/lib/md/edit';
import DeleteIcon from 'react-icons/lib/md/delete';
import CloseIcon from 'react-icons/lib/md/close';

import { Modal, Tooltip, Dimmed } from 'components';

const Wrapper = styled.div`
  display: flex;
  flex-direction: column;
  postion: relative;
  width: 1100px;

  ${media.mobile`
    width: calc(100vw - 2rem);
  `}

  background: white;
  box-shadow: 0 10px 20px rgba(0,0,0,0.19), 0 6px 6px rgba(0,0,0,0.23);
`

const Header = styled.div`
  position: relative;
  display: flex;

  background: ${oc.gray[1]};

  .title {
    padding: 1.8rem 2rem;
    color: ${oc.gray[8]};
    font-size: 1.5rem;
  }

  .actions {
    position: absolute;
    top: 0;
    right: 0;
    width: 8rem;
    height: 100%;
    display: flex;
    align-items: center;
    justify-content: center;
  }
`;

const CircleButton = styled.div`
  height: 2rem;
  width: 2rem;
  display: flex;
  align-items: center;
  justify-content: center;
  margin: 1px;

  color: ${oc.gray[6]};

  border-radius: 1rem;
  font-size: 1.5rem;

  &:hover {
    color: ${oc.indigo[6]};
  }

  &.delete {
    &:hover {
      color: ${oc.pink[6]};
    }
  }
`

const Body = styled.div`
  display: block;
  margin: 1rem;

  height: 620px;
  ${media.mobile`
    height: calc(100vh - 12rem);
  `}

  overflow: scroll;
`

const BalanceSection = styled.div`
  display: flex;
  flex-direction: column;
  margin: 0.5rem auto;
  color: ${oc.gray[9]};

  .header {
    margin: 16px;
    font-size: 20px;
    font-weight: 600;
  }

  .sectionbody {
    display: flex;
    flex-wrap: wrap;
  }

  .sectioncolumn {
    flex: 1;
    min-width: 300px;
  }

  .body {
    display: flex;
    flex-direction: row;
    flex: 1;
    margin: 10px;

    .left {
      width: 100px;
      text-align: center;
      font-size: 22px;
      color: ${oc.gray[6]};
    }

    .right {
      display: flex;
      flex-direction: column;
      flex: 1;

      .data {
        flex: 1;
        font-size: 16px;
        margin: 6px;
      }
    }
  }
`

const ProgressBarWrapper = styled.div`
  margin: 6px 0;
`;

const ProgressBarContainer = styled.div`
  display: flex;
  width: 100%;
  height: 24px;
  background: ${oc.gray[2]};
  border-radius: 4px;
  overflow: hidden;
`;

const ProgressSegment = styled.div`
  height: 100%;
  transition: width 0.3s ease;
`;

const ProgressLabels = styled.div`
  display: flex;
  justify-content: space-between;
  font-size: 14px;
  color: ${oc.gray[6]};
  margin-top: 4px;
`;

const ProgressLegend = styled.div`
  display: flex;
  gap: 1rem;
  margin: 8px 0;

  .legend-item {
    display: flex;
    align-items: center;
    gap: 4px;
    font-size: 14px;
    color: ${oc.gray[6]};

    .legend-color {
      width: 14px;
      height: 14px;
      border-radius: 2px;
    }
  }
`;

const BalanceField = styled.div`
  display: flex;
  justify-content: space-between;
  padding: 6px 14px;
  font-size: 16px;

  .label {
    color: ${oc.gray[6]};
  }

  .value {
    color: ${oc.gray[9]};
    font-weight: 500;
  }
`;

const InvariantBadge = styled.span`
  display: inline-block;
  padding: 2px 8px;
  border-radius: 4px;
  font-size: 12px;
  font-weight: 600;
  color: white;
  background: ${p => p.ok ? oc.green[5] : oc.red[5]};
`;

const VersionInfo = styled.div`
  margin: 12px;
  font-size: 12px;
  color: ${oc.gray[5]};
`;

const formatBytes = (bytes) => {
  if (bytes === 0) return '0 B';
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  const i = Math.floor(Math.log(bytes) / Math.log(1024));
  return (bytes / Math.pow(1024, i)).toFixed(1) + ' ' + units[i];
};

const formatSeconds = (seconds) => {
  if (seconds === 0) return '0s';
  const h = Math.floor(seconds / 3600);
  const m = Math.floor((seconds % 3600) / 60);
  const s = seconds % 60;
  const parts = [];
  if (h > 0) parts.push(h + 'h');
  if (m > 0) parts.push(m + 'm');
  if (s > 0 || parts.length === 0) parts.push(s + 's');
  return parts.join(' ');
};

const checkInvariant = (balance) => {
  const dataOk = (balance.data_used || 0) + (balance.data_reserved || 0) + (balance.data_available || 0) === (balance.data_total || 0);
  const voiceOk = (balance.voice_used || 0) + (balance.voice_reserved || 0) + (balance.voice_available || 0) === (balance.voice_total || 0);
  const smsOk = (balance.sms_used || 0) + (balance.sms_available || 0) === (balance.sms_total || 0);
  return dataOk && voiceOk && smsOk;
};

const BalanceProgressBar = ({ total, used, reserved, available, formatter }) => {
  const t = total || 0;
  const u = used || 0;
  const r = reserved || 0;
  const a = available || 0;

  const usedPct = t > 0 ? (u / t * 100) : 0;
  const reservedPct = t > 0 ? (r / t * 100) : 0;
  const availablePct = t > 0 ? (a / t * 100) : 0;

  return (
    <ProgressBarWrapper>
      <ProgressBarContainer>
        <ProgressSegment style={{width: usedPct + '%', background: oc.red[5]}} />
        <ProgressSegment style={{width: reservedPct + '%', background: oc.orange[5]}} />
        <ProgressSegment style={{width: availablePct + '%', background: oc.green[5]}} />
      </ProgressBarContainer>
      <ProgressLabels>
        <span>Used: {formatter(u)} ({usedPct.toFixed(1)}%)</span>
        <span>Reserved: {formatter(r)} ({reservedPct.toFixed(1)}%)</span>
        <span>Available: {formatter(a)} ({availablePct.toFixed(1)}%)</span>
      </ProgressLabels>
      <ProgressLabels>
        <span>Total: {formatter(t)}</span>
      </ProgressLabels>
    </ProgressBarWrapper>
  );
};

const View = ({ visible, disableOnClickOutside, balance, onEdit, onDelete, onHide }) => {
  const imsi = (balance || {}).imsi;
  const version = (balance || {}).version;
  const invariantOk = checkInvariant(balance || {});

  return (
    <div>
      <Modal
        visible={visible}
        onOutside={onHide}
        disableOnClickOutside={disableOnClickOutside}>
        <Wrapper>
          <Header>
            <div className="title">{imsi}</div>
            <div className="actions">
              <Tooltip content='Edit' width="60px">
                <CircleButton onClick={() => onEdit(imsi)}><EditIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Delete' width="60px">
                <CircleButton className="delete" onClick={() => onDelete(imsi)}><DeleteIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Close' width="60px">
                <CircleButton className="delete" onClick={onHide}><CloseIcon/></CircleButton>
              </Tooltip>
            </div>
          </Header>
          <Body>
            <BalanceSection>
              <div className="header">
                Tariff Balance
                <span style={{marginLeft: '1rem'}}>
                  Invariant: <InvariantBadge ok={invariantOk}>{invariantOk ? 'OK' : 'VIOLATED'}</InvariantBadge>
                </span>
              </div>
              <ProgressLegend>
                <div className="legend-item">
                  <div className="legend-color" style={{background: oc.red[5]}} />
                  <span>Used</span>
                </div>
                <div className="legend-item">
                  <div className="legend-color" style={{background: oc.orange[5]}} />
                  <span>Reserved</span>
                </div>
                <div className="legend-item">
                  <div className="legend-color" style={{background: oc.green[5]}} />
                  <span>Available</span>
                </div>
              </ProgressLegend>
              <div className="sectionbody">
                <div className="sectioncolumn">
                  <div className="header">Data Balance</div>
                  <BalanceProgressBar
                    total={(balance || {}).data_total}
                    used={(balance || {}).data_used}
                    reserved={(balance || {}).data_reserved}
                    available={(balance || {}).data_available}
                    formatter={formatBytes}
                  />
                  <BalanceField>
                    <span className="label">data_total</span>
                    <span className="value">{formatBytes((balance || {}).data_total || 0)}</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">data_used</span>
                    <span className="value">{formatBytes((balance || {}).data_used || 0)}</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">data_reserved</span>
                    <span className="value">{formatBytes((balance || {}).data_reserved || 0)}</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">data_available</span>
                    <span className="value">{formatBytes((balance || {}).data_available || 0)}</span>
                  </BalanceField>
                </div>
                <div className="sectioncolumn">
                  <div className="header">Voice Balance</div>
                  <BalanceProgressBar
                    total={(balance || {}).voice_total}
                    used={(balance || {}).voice_used}
                    reserved={(balance || {}).voice_reserved}
                    available={(balance || {}).voice_available}
                    formatter={formatSeconds}
                  />
                  <BalanceField>
                    <span className="label">voice_total</span>
                    <span className="value">{formatSeconds((balance || {}).voice_total || 0)}</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">voice_used</span>
                    <span className="value">{formatSeconds((balance || {}).voice_used || 0)}</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">voice_reserved</span>
                    <span className="value">{formatSeconds((balance || {}).voice_reserved || 0)}</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">voice_available</span>
                    <span className="value">{formatSeconds((balance || {}).voice_available || 0)}</span>
                  </BalanceField>
                </div>
                <div className="sectioncolumn">
                  <div className="header">SMS Balance</div>
                  <BalanceProgressBar
                    total={(balance || {}).sms_total}
                    used={(balance || {}).sms_used}
                    reserved={0}
                    available={(balance || {}).sms_available}
                    formatter={(v) => v + ' msgs'}
                  />
                  <BalanceField>
                    <span className="label">sms_total</span>
                    <span className="value">{(balance || {}).sms_total || 0} msgs</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">sms_used</span>
                    <span className="value">{(balance || {}).sms_used || 0} msgs</span>
                  </BalanceField>
                  <BalanceField>
                    <span className="label">sms_available</span>
                    <span className="value">{(balance || {}).sms_available || 0} msgs</span>
                  </BalanceField>
                </div>
              </div>
            </BalanceSection>
            <VersionInfo>
              version: {version !== undefined ? version : 'N/A'}
              {(balance || {}).created_at &&
                <span style={{marginLeft: '2rem'}}>
                  Created Time: {new Date(balance.created_at).toLocaleString()}
                </span>
              }
              {(balance || {}).updated_at &&
                <span style={{marginLeft: '2rem'}}>
                  Updated Time: {new Date(balance.updated_at).toLocaleString()}
                </span>
              }
            </VersionInfo>
          </Body>
        </Wrapper>
      </Modal>
      <Dimmed visible={visible}/>
    </div>
  )
}

export default View;
