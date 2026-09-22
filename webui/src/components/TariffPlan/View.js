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
  width: 1300px;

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

  height: 750px;
  ${media.mobile`
    height: calc(100vh - 12rem);
  `}

  overflow: scroll;
`

const Pdn = styled.div`
  display: flex;
  flex-direction: column;
  margin: 0 auto;
  color: ${oc.gray[9]};

  .header {
    margin: 12px;
    font-size: 20px;
    font-weight: bold;
    color: ${oc.gray[7]};
    border-bottom: 2px solid ${oc.gray[3]};
    padding-bottom: 8px;
  }
`

const SliceTable = styled.div`
  margin: 16px;
  overflow-x: auto;

  table {
    width: 100%;
    border-collapse: collapse;
    font-size: 14px;

    th, td {
      border: 1px solid ${oc.gray[3]};
      padding: 8px 10px;
      text-align: left;
      white-space: nowrap;
    }

    th {
      background: ${oc.gray[2]};
      color: ${oc.gray[7]};
      font-weight: 600;
    }

    td {
      color: ${oc.gray[8]};
    }

    tr:nth-child(even) {
      background: ${oc.gray[0]};
    }
  }
`

const StatusBadge = styled.span`
  display: inline-block;
  padding: 0.15rem 0.5rem;
  border-radius: 0.25rem;
  font-size: 12px;
  color: white;
  background: ${p => p.status === 'active' ? oc.green[5] : oc.red[5]};
`;

const formatDate = (dateStr) => {
  if (!dateStr) return '';
  return new Date(dateStr).toLocaleString();
}

const View = ({ visible, disableOnClickOutside, tariffPlan, onEdit, onDelete, onHide }) => {
  const plan_id = (tariffPlan || {}).plan_id;
  const status = (tariffPlan || {}).status;
  const created_at = (tariffPlan || {}).created_at;
  const updated_at = (tariffPlan || {}).updated_at;
  const quota_per_grant = (tariffPlan || {}).quota_per_grant;
  const validity_time = (tariffPlan || {}).validity_time;
  const volume_threshold = (tariffPlan || {}).volume_threshold;
  const rules = ((tariffPlan || {}).rules || []);

  const BYTES_UNITS = ['bytes', 'KB', 'MB', 'GB', 'TB'];
  const BYTES_MULT  = [1, 1024, 1024*1024, 1024*1024*1024, 1024*1024*1024*1024];
  const TIME_UNITS  = ['s', 'min', 'h'];
  const TIME_MULT   = [1, 60, 3600];

  function fmtBytes(n) {
    const v = Number(n) || 0;
    for (let i = BYTES_MULT.length - 1; i >= 0; i--) {
      if (v >= BYTES_MULT[i] && v % BYTES_MULT[i] === 0) return (v / BYTES_MULT[i]) + ' ' + BYTES_UNITS[i];
    }
    return v + ' bytes';
  }

  function fmtTime(n) {
    const v = Number(n) || 0;
    for (let i = TIME_MULT.length - 1; i >= 0; i--) {
      if (v >= TIME_MULT[i] && v % TIME_MULT[i] === 0) return (v / TIME_MULT[i]) + ' ' + TIME_UNITS[i];
    }
    return v + ' s';
  }

  return (
    <div>
      <Modal
        visible={visible}
        onOutside={onHide}
        disableOnClickOutside={disableOnClickOutside}>
        <Wrapper>
          <Header>
            <div className="title">{plan_id}</div>
            <div className="actions">
              <Tooltip content='Edit' width="60px">
                <CircleButton onClick={() => onEdit(plan_id)}><EditIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Delete' width="60px">
                <CircleButton className="delete" onClick={() => onDelete(plan_id)}><DeleteIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Close' width="60px">
                <CircleButton className="delete" onClick={onHide}><CloseIcon/></CircleButton>
              </Tooltip>
            </div>
          </Header>
          <Body>
            <Pdn>
              <div className="header">
                Plan Information
              </div>
              <div style={{display:'flex',margin:'0px 32px',gap:'24px'}}>
                <div style={{width:'200px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Plan ID</div>
                <div style={{width:'160px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Status</div>
                <div style={{width:'200px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Created Time</div>
                <div style={{flex:'1',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Updated Time</div>
              </div>
              <div style={{display:'flex',margin:'0px 32px',gap:'24px'}}>
                <div style={{width:'200px',fontSize:'16px',margin:'6px'}}>{plan_id}</div>
                <div style={{width:'160px',fontSize:'16px',margin:'6px'}}>
                  <StatusBadge status={status}>{status}</StatusBadge>
                </div>
                <div style={{width:'200px',fontSize:'16px',margin:'6px'}}>{formatDate(created_at)}</div>
                <div style={{flex:'1',fontSize:'16px',margin:'6px'}}>{formatDate(updated_at)}</div>
              </div>
            </Pdn>
            <Pdn>
              <div className="header">
                Plan Defaults
              </div>
              <div style={{display:'flex',margin:'0px 32px',gap:'24px'}}>
                <div style={{width:'200px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Quota per Grant</div>
                <div style={{width:'160px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Validity Time</div>
                <div style={{width:'200px',fontSize:'16px',margin:'6px',color:oc.gray[6]}}>Volume Threshold</div>
              </div>
              <div style={{display:'flex',margin:'0px 32px',gap:'24px'}}>
                <div style={{width:'200px',fontSize:'16px',margin:'6px'}}>{quota_per_grant != null ? fmtBytes(quota_per_grant) : 'N/A'}</div>
                <div style={{width:'160px',fontSize:'16px',margin:'6px'}}>{validity_time != null ? fmtTime(validity_time) : 'N/A'}</div>
                <div style={{width:'200px',fontSize:'16px',margin:'6px'}}>{volume_threshold != null ? fmtBytes(volume_threshold) : 'N/A'}</div>
              </div>
            </Pdn>
            <Pdn>
              <div className="header">
                Rules ({rules.length})
              </div>
              <SliceTable>
                <table>
                  <thead>
                    <tr>
                      <th>Rule ID</th>
                      <th>APN</th>
                      <th>Rating Group</th>
                      <th>Service ID</th>
                      <th>Charging Type</th>
                      <th>Unit</th>
                      <th>Quota</th>
                      <th>Validity</th>
                      <th>Vol Threshold</th>
                      <th>Priority</th>
                      <th>Status</th>
                    </tr>
                  </thead>
                  <tbody>
                    {rules.map((rule, index) =>
                      <tr key={index}>
                        <td>{rule.rule_id || ''}</td>
                        <td>{rule.apn || ''}</td>
                        <td>{rule.rating_group != null ? rule.rating_group : ''}</td>
                        <td>{rule.service_identifier != null ? rule.service_identifier : ''}</td>
                        <td>{rule.charging_type || ''}</td>
                        <td>{rule.unit || ''}</td>
                        <td>{rule.quota_per_grant != null ? fmtBytes(rule.quota_per_grant) : ''}</td>
                        <td>{rule.validity_time != null ? fmtTime(rule.validity_time) : ''}</td>
                        <td>{rule.volume_threshold != null ? fmtBytes(rule.volume_threshold) : ''}</td>
                        <td>{rule.priority != null ? rule.priority : ''}</td>
                        <td>{rule.status || ''}</td>
                      </tr>
                    )}
                    {rules.length === 0 &&
                      <tr>
                        <td colSpan="11" style={{textAlign: 'center', color: oc.gray[5]}}>No rules defined</td>
                      </tr>
                    }
                  </tbody>
                </table>
              </SliceTable>
            </Pdn>
          </Body>
        </Wrapper>
      </Modal>
      <Dimmed visible={visible}/>
    </div>
  )
}

export default View;
